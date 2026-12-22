/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2024 EarPort Contributors
 */

#include "aap_protocol.h"
#include <glib.h>
#include <stdio.h>
#include <string.h>

/* Pre-built packets */
const uint8_t AAP_PKT_HANDSHAKE[AAP_HANDSHAKE_SIZE] = {
    0x00, 0x00, 0x04, 0x00, 0x01, 0x00, 0x02, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
};

const uint8_t AAP_PKT_REQUEST_NOTIFICATIONS[AAP_REQUEST_NOTIF_SIZE] = {
    0x04, 0x00, 0x04, 0x00, 0x0F, 0x00, 0xFF, 0xFF, 0xFF, 0xFF
};

const uint8_t AAP_PKT_SET_FEATURES[AAP_SET_FEATURES_SIZE] = {
    0x04, 0x00, 0x04, 0x00, 0x4D, 0x00, 0xFF, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00
};

const uint8_t AAP_PKT_REQUEST_PROXIMITY_KEYS[AAP_PROXIMITY_KEYS_REQ_SIZE] = {
    0x04, 0x00, 0x04, 0x00, AAP_OPCODE_PROXIMITY_KEYS_REQ, 0x00, 0x05, 0x00
};

const uint8_t AAP_PKT_MIC_START[AAP_MIC_START_SIZE] = {
    0x04, 0x00, 0x04, 0x00, AAP_OPCODE_MIC_STREAM, 0x00, 0x00, 0x00, 0x09, 0x00,
    0x00, 0x01, 0x82, 0x00, 0x00, 0x00, 0x04, 0x96, 0x00
};

const uint8_t AAP_PKT_MIC_STOP[AAP_MIC_STOP_SIZE] = {
    0x04, 0x00, 0x04, 0x00, AAP_OPCODE_MIC_STREAM, 0x00, 0x00, 0x00, 0x02, 0x00, 0x03, 0x01
};

#define RELAY_HEADER_SIZE 15
#define MIC_AUDIO_HEADER_SIZE 22
#define MIC_FRAME_HEADER_SIZE 5   /* Timestamp (4), length (1) */

bool aap_mic_audio_next_frame(const AapMicAudio *audio, size_t *offset, const uint8_t **frame,
                              size_t *frame_len)
{
    if (*offset + MIC_FRAME_HEADER_SIZE > audio->len)
        return false;
    size_t len = audio->frames[*offset + 4];
    size_t start = *offset + MIC_FRAME_HEADER_SIZE;
    if (len == 0 || start + len > audio->len)
        return false;
    *frame = audio->frames + start;
    *frame_len = len;
    *offset = start + len;
    return true;
}

bool aap_has_valid_header(const uint8_t *data, size_t len)
{
    if (data == NULL || len < AAP_HEADER_SIZE)
        return false;

    return (data[0] == AAP_HEADER_BYTE0 &&
            data[1] == AAP_HEADER_BYTE1 &&
            data[2] == AAP_HEADER_BYTE2 &&
            data[3] == AAP_HEADER_BYTE3);
}

uint8_t aap_get_opcode(const uint8_t *data, size_t len)
{
    if (data == NULL || len < 5)
        return 0;
    return data[4];
}

AapParseResult aap_parse_battery(const uint8_t *data, size_t len, AapBatteryData *battery)
{
    if (len < AAP_MIN_BATTERY_SIZE)
        return AAP_PARSE_INCOMPLETE;

    /* Header: 04 00 04 00 04 00 [count] ... */
    if (data[4] != AAP_OPCODE_BATTERY || data[5] != 0x00)
        return AAP_PARSE_MALFORMED;

    uint8_t count = data[6];
    if (count == 0 || count > 3)
        return AAP_PARSE_MALFORMED;

    /* Verify we have enough data: header (7) + count * 5 bytes per component */
    size_t expected_len = 7 + (count * 5);
    if (len < expected_len)
        return AAP_PARSE_INCOMPLETE;

    /* Initialize to unavailable */
    battery->left_level = -1;
    battery->right_level = -1;
    battery->case_level = -1;
    battery->left_status = BATTERY_STATUS_UNKNOWN;
    battery->right_status = BATTERY_STATUS_UNKNOWN;
    battery->case_status = BATTERY_STATUS_UNKNOWN;
    battery->primary_known = false;
    battery->primary_left = true;

    /* Parse each component (5 bytes: component, spacer, level, status, end_marker) */
    for (uint8_t i = 0; i < count; i++) {
        size_t offset = 7 + (i * 5);
        uint8_t component = data[offset];
        uint8_t level = data[offset + 2];
        uint8_t status = data[offset + 3];

        BatteryStatus bat_status;
        switch (status) {
        case 0x01:
            bat_status = BATTERY_STATUS_CHARGING;
            break;
        case 0x02:
            bat_status = BATTERY_STATUS_DISCHARGING;
            break;
        case 0x04:
            bat_status = BATTERY_STATUS_DISCONNECTED;
            break;
        default:
            bat_status = BATTERY_STATUS_UNKNOWN;
            break;
        }

        /* A disconnected component (e.g. the case once both pods are out)
         * reports level 0: treat it as unavailable rather than empty. */
        if (bat_status == BATTERY_STATUS_DISCONNECTED)
            level = 0xFF;

        /* The primary pod is listed first */
        if (!battery->primary_known &&
            (component == AAP_BATTERY_LEFT || component == AAP_BATTERY_RIGHT)) {
            battery->primary_known = true;
            battery->primary_left = component == AAP_BATTERY_LEFT;
        }

        switch (component) {
        case AAP_BATTERY_SINGLE:
            /* AirPods Max: single battery, store in left_level */
            battery->left_level = (level <= 100) ? (int8_t)level : -1;
            battery->left_status = bat_status;
            break;
        case AAP_BATTERY_LEFT:
            battery->left_level = (level <= 100) ? (int8_t)level : -1;
            battery->left_status = bat_status;
            break;
        case AAP_BATTERY_RIGHT:
            battery->right_level = (level <= 100) ? (int8_t)level : -1;
            battery->right_status = bat_status;
            break;
        case AAP_BATTERY_CASE:
            battery->case_level = (level <= 100) ? (int8_t)level : -1;
            battery->case_status = bat_status;
            break;
        }
    }

    return AAP_PARSE_OK;
}

AapParseResult aap_parse_ear_detection(const uint8_t *data, size_t len, AapEarDetectionData *ear)
{
    /* Packet: 04 00 04 00 06 00 [primary] [secondary] */
    if (len < 8)
        return AAP_PARSE_INCOMPLETE;

    if (data[4] != AAP_OPCODE_EAR_DETECTION || data[5] != 0x00)
        return AAP_PARSE_MALFORMED;

    uint8_t primary_status = data[6];
    uint8_t secondary_status = data[7];

    ear->primary_in_ear = (primary_status == AAP_EAR_IN_EAR);
    ear->secondary_in_ear = (secondary_status == AAP_EAR_IN_EAR);
    ear->primary_in_case = (primary_status == AAP_EAR_IN_CASE);
    ear->secondary_in_case = (secondary_status == AAP_EAR_IN_CASE);
    ear->primary_status = primary_status;
    ear->secondary_status = secondary_status;

    return AAP_PARSE_OK;
}

AapParseResult aap_parse_noise_control(const uint8_t *data, size_t len, NoiseControlMode *mode)
{
    /* Control response: 04 00 04 00 09 00 0D [mode] ... */
    if (len < 8)
        return AAP_PARSE_INCOMPLETE;

    if (data[4] != AAP_OPCODE_CONTROL || data[6] != AAP_CTRL_NOISE_CONTROL)
        return AAP_PARSE_MALFORMED;

    uint8_t mode_byte = data[7];
    switch (mode_byte) {
    case 0x01:
        *mode = NOISE_CONTROL_OFF;
        break;
    case 0x02:
        *mode = NOISE_CONTROL_ANC;
        break;
    case 0x03:
        *mode = NOISE_CONTROL_TRANSPARENCY;
        break;
    case 0x04:
        *mode = NOISE_CONTROL_ADAPTIVE;
        break;
    default:
        /* Not seen so far: shown as off, but logged to find out */
        g_message("Unknown noise control mode byte 0x%02X", mode_byte);
        *mode = NOISE_CONTROL_OFF;
        break;
    }

    return AAP_PARSE_OK;
}

static AapParseResult aap_parse_metadata(const uint8_t *data, size_t len, AapMetadata *metadata)
{
    /* Metadata packet: 04 00 04 00 1D 00 [5 bytes] [device_name\0] [model_number\0] [manufacturer\0] */
    if (len < 11)
        return AAP_PARSE_INCOMPLETE;

    memset(metadata, 0, sizeof(AapMetadata));

    /* Skip header (4) + opcode (1) + 00 (1) + 5 unknown bytes = position 11 */
    size_t pos = 11;

    /* Extract null-terminated strings */
    size_t i;

    /* Device name */
    i = 0;
    while (pos < len && data[pos] != '\0' && i < sizeof(metadata->device_name) - 1) {
        metadata->device_name[i++] = data[pos++];
    }
    metadata->device_name[i] = '\0';
    if (pos < len && data[pos] == '\0') pos++;  /* Skip null terminator */

    /* Model number */
    i = 0;
    while (pos < len && data[pos] != '\0' && i < sizeof(metadata->model_number) - 1) {
        metadata->model_number[i++] = data[pos++];
    }
    metadata->model_number[i] = '\0';
    if (pos < len && data[pos] == '\0') pos++;

    /* Manufacturer */
    i = 0;
    while (pos < len && data[pos] != '\0' && i < sizeof(metadata->manufacturer) - 1) {
        metadata->manufacturer[i++] = data[pos++];
    }
    metadata->manufacturer[i] = '\0';

    return AAP_PARSE_OK;
}

static AapParseResult aap_parse_proximity_keys(const uint8_t *data, size_t len,
                                              AapProximityKeys *keys)
{
    /* 04 00 04 00 31 00 [count] then per key: [type] 00 [length] 00 [key] */
    if (len < 7)
        return AAP_PARSE_INCOMPLETE;

    memset(keys, 0, sizeof(*keys));
    size_t offset = 7;

    for (uint8_t i = 0; i < data[6]; i++) {
        if (offset + 4 > len)
            return AAP_PARSE_INCOMPLETE;

        uint8_t type = data[offset];
        size_t key_len = data[offset + 2];
        offset += 4;
        if (offset + key_len > len)
            return AAP_PARSE_INCOMPLETE;

        if (key_len == AAP_PROXIMITY_KEY_SIZE && type == AAP_PROXIMITY_KEY_IRK) {
            memcpy(keys->irk, data + offset, AAP_PROXIMITY_KEY_SIZE);
            keys->has_irk = true;
        } else if (key_len == AAP_PROXIMITY_KEY_SIZE && type == AAP_PROXIMITY_KEY_ENC) {
            memcpy(keys->enc, data + offset, AAP_PROXIMITY_KEY_SIZE);
            keys->has_enc = true;
        }
        offset += key_len;
    }

    return AAP_PARSE_OK;
}

/* 04 00 04 00 57 00 [length, 2 bytes LE] [type] [status] [?] [?] [?]
 * [rewind / 5 s] [confidence] */
static AapParseResult aap_parse_sleep_detection(const uint8_t *data, size_t len,
                                                AapSleepDetection *sleep)
{
    if (len < 9)
        return AAP_PARSE_INCOMPLETE;

    size_t payload = data[6] | (data[7] << 8);
    if (payload < 1 || len < 8 + payload)
        return AAP_PARSE_INCOMPLETE;

    memset(sleep, 0, sizeof(*sleep));
    sleep->msg_type = data[8];
    if (sleep->msg_type != AAP_SLEEP_MSG_STATUS)
        return AAP_PARSE_OK;

    if (payload < 7)
        return AAP_PARSE_MALFORMED;
    sleep->status = data[9];
    sleep->rewind_seconds = 5 * data[13];
    sleep->confidence = data[14];
    return AAP_PARSE_OK;
}

/* 04 00 04 00 0E 00 [address, least significant byte first] [type]; all
 * zero when nothing plays; type 20 while the HD microphone streams (19/12) */
static AapParseResult aap_parse_audio_source(const uint8_t *data, size_t len,
                                             AapAudioSource *source)
{
    if (len < 13)
        return AAP_PARSE_INCOMPLETE;

    memset(source, 0, sizeof(*source));
    if (data[12] > AAP_AUDIO_SOURCE_MEDIA && data[12] != AAP_AUDIO_SOURCE_MIC)
        return AAP_PARSE_MALFORMED;
    source->type = (AapAudioSourceType)data[12];
    if (source->type != AAP_AUDIO_SOURCE_NONE)
        snprintf(source->address, sizeof(source->address), "%02X:%02X:%02X:%02X:%02X:%02X",
                 data[11], data[10], data[9], data[8], data[7], data[6]);
    return AAP_PARSE_OK;
}

/* 04 00 04 00 2E 00 01 [state] [count] ([address] [status] [flags])... */
static AapParseResult aap_parse_hosts(const uint8_t *data, size_t len, AapHosts *hosts)
{
    if (len < 9)
        return AAP_PARSE_INCOMPLETE;

    memset(hosts, 0, sizeof(*hosts));
    hosts->state = data[7];
    uint8_t count = data[8];
    if (len < 9 + (size_t)count * 8)
        return AAP_PARSE_INCOMPLETE;

    for (uint8_t i = 0; i < count && i < AAP_MAX_HOSTS; i++) {
        const uint8_t *entry = data + 9 + i * 8;
        snprintf(hosts->hosts[i].address, sizeof(hosts->hosts[i].address),
                 "%02X:%02X:%02X:%02X:%02X:%02X",
                 entry[0], entry[1], entry[2], entry[3], entry[4], entry[5]);
        hosts->hosts[i].status = entry[6];
        hosts->hosts[i].flags = entry[7];
        hosts->count++;
    }
    return AAP_PARSE_OK;
}

static AapParseResult parse_control_packet(const uint8_t *data, size_t len, AapParsedPacket *result)
{
    if (len < 8)
        return AAP_PARSE_INCOMPLETE;

    uint8_t ctrl_id = data[6];

    switch (ctrl_id) {
    case AAP_CTRL_NOISE_CONTROL:
        result->type = AAP_PKT_TYPE_NOISE_CONTROL;
        return aap_parse_noise_control(data, len, &result->data.noise_control);

    case AAP_CTRL_CONV_AWARENESS:
        result->type = AAP_PKT_TYPE_CONV_AWARENESS;
        result->data.conversational_awareness = (data[7] == 0x01);
        return AAP_PARSE_OK;

    case AAP_CTRL_LISTENING_MODES:
        result->type = AAP_PKT_TYPE_LISTENING_MODES;
        {
            uint8_t modes = data[7];
            result->data.listening_modes.raw_value = modes;
            result->data.listening_modes.off_enabled = (modes & AAP_LISTENING_MODE_OFF) != 0;
            result->data.listening_modes.transparency_enabled = (modes & AAP_LISTENING_MODE_TRANSPARENCY) != 0;
            result->data.listening_modes.anc_enabled = (modes & AAP_LISTENING_MODE_ANC) != 0;
            result->data.listening_modes.adaptive_enabled = (modes & AAP_LISTENING_MODE_ADAPTIVE) != 0;
        }
        return AAP_PARSE_OK;

    case AAP_CTRL_ADAPTIVE_LEVEL:
        /* Announced on connection, like the settings */
        result->type = AAP_PKT_TYPE_ADAPTIVE_LEVEL;
        result->data.adaptive_level = data[7] > 100 ? 100 : data[7];
        return AAP_PARSE_OK;

    default:
        /* Other settings: keep the raw value, missing bytes read as zero */
        result->type = AAP_PKT_TYPE_CONTROL_SETTING;
        result->data.control_setting.id = ctrl_id;
        memset(result->data.control_setting.value, 0, sizeof(result->data.control_setting.value));
        for (size_t i = 0; i < 4 && 7 + i < len; i++)
            result->data.control_setting.value[i] = data[7 + i];
        return AAP_PARSE_OK;
    }
}

/* The value after a key of an OPACK dictionary, encoding included; NULL
 * unless it is an unsigned integer.
 * shortcut: looks for the key instead of reading the whole dictionary, write
 * a real reader if other messages are needed. */
static const uint8_t *relay_integer(const uint8_t *data, size_t len, const char *key,
                                    size_t *size)
{
    size_t key_len = strlen(key);
    for (size_t i = 0; i + 1 + key_len < len; i++) {
        if (data[i] != 0x40 + key_len || memcmp(data + i + 1, key, key_len) != 0)
            continue;
        const uint8_t *value = data + i + 1 + key_len;
        if (*value >= 0x08 && *value <= 0x2F)       /* 0 to 39 */
            *size = 1;
        else if (*value >= 0x30 && *value <= 0x33)  /* 1, 2, 4 or 8 bytes, LE */
            *size = 1 + ((size_t)1 << (*value - 0x30));
        else
            return NULL;
        return value + *size <= data + len ? value : NULL;
    }
    return NULL;
}

/* 04 00 04 00 11 00 [address, reversed] [length, LE] 01 [OPACK dictionary] */
static AapParseResult parse_relay(const uint8_t *data, size_t len, AapParsedPacket *result)
{
    static const char wanted[] = "\x59" "audioRoutingHijackRequest" "\x01";
    if (len < RELAY_HEADER_SIZE || data[14] != 0x01)
        return AAP_PARSE_UNKNOWN_OPCODE;
    const uint8_t *message = data + RELAY_HEADER_SIZE;
    size_t message_len = len - RELAY_HEADER_SIZE;

    bool request = false;
    for (size_t i = 0; !request && i + sizeof(wanted) - 1 <= message_len; i++)
        request = memcmp(message + i, wanted, sizeof(wanted) - 1) == 0;
    size_t id_len, score_len;
    const uint8_t *id = relay_integer(message, message_len, "audioRoutingRequestID", &id_len);
    const uint8_t *score = relay_integer(message, message_len, "audioRoutingScore", &score_len);
    if (!request || id == NULL || score == NULL)
        return AAP_PARSE_UNKNOWN_OPCODE;

    AapHandoverRequest *out = &result->data.handover_request;
    result->type = AAP_PKT_TYPE_HANDOVER_REQUEST;
    snprintf(out->address, sizeof(out->address), "%02X:%02X:%02X:%02X:%02X:%02X",
             data[11], data[10], data[9], data[8], data[7], data[6]);
    memcpy(out->id, id, id_len);
    out->id_len = (uint8_t)id_len;
    out->score = score_len == 1 ? (uint32_t)(score[0] - 0x08) : 0;
    for (size_t i = 1; i < score_len && i <= 4; i++)
        out->score |= (uint32_t)score[i] << (8 * (i - 1));
    return AAP_PARSE_OK;
}

AapParseResult aap_parse_packet(const uint8_t *data, size_t len, AapParsedPacket *result)
{
    if (!aap_has_valid_header(data, len))
        return AAP_PARSE_INVALID_HEADER;

    if (len < 5)
        return AAP_PARSE_INCOMPLETE;

    uint8_t opcode = data[4];
    result->type = AAP_PKT_TYPE_UNKNOWN;

    switch (opcode) {
    case AAP_OPCODE_BATTERY:
        result->type = AAP_PKT_TYPE_BATTERY;
        return aap_parse_battery(data, len, &result->data.battery);

    case AAP_OPCODE_EAR_DETECTION:
        result->type = AAP_PKT_TYPE_EAR_DETECTION;
        return aap_parse_ear_detection(data, len, &result->data.ear_detection);

    case AAP_OPCODE_CONTROL:
        return parse_control_packet(data, len, result);

    case AAP_OPCODE_CA_DETECTION:
        result->type = AAP_PKT_TYPE_CA_DETECTION;
        /* Packet: 04 00 04 00 4B 00 02 00 01 [level] */
        if (len < 10)
            return AAP_PARSE_INCOMPLETE;
        result->data.ca_volume_level = data[9];
        return AAP_PARSE_OK;

    case AAP_OPCODE_STEM_PRESS:
        result->type = AAP_PKT_TYPE_STEM_PRESS;
        if (len < 8)
            return AAP_PARSE_INCOMPLETE;
        result->data.stem_press = data[6];
        return AAP_PARSE_OK;

    case AAP_OPCODE_PROXIMITY_KEYS_RSP:
        result->type = AAP_PKT_TYPE_PROXIMITY_KEYS;
        return aap_parse_proximity_keys(data, len, &result->data.proximity_keys);

    case AAP_OPCODE_HOSTS:
        result->type = AAP_PKT_TYPE_HOSTS;
        return aap_parse_hosts(data, len, &result->data.hosts);

    case AAP_OPCODE_AUDIO_SOURCE:
        result->type = AAP_PKT_TYPE_AUDIO_SOURCE;
        return aap_parse_audio_source(data, len, &result->data.audio_source);

    case AAP_OPCODE_SLEEP_DETECTION:
        result->type = AAP_PKT_TYPE_SLEEP_DETECTION;
        return aap_parse_sleep_detection(data, len, &result->data.sleep_detection);

    case AAP_OPCODE_METADATA:
        result->type = AAP_PKT_TYPE_METADATA;
        return aap_parse_metadata(data, len, &result->data.metadata);

    case AAP_OPCODE_RELAY_FROM:
        return parse_relay(data, len, result);

    case AAP_OPCODE_MIC_STREAM:
        /* The bytes of our own MIC_STOP; their answer to it ends in 04 01 */
        if (len == AAP_MIC_STOP_SIZE && memcmp(data, AAP_PKT_MIC_STOP, len) == 0) {
            result->type = AAP_PKT_TYPE_MIC_WANTED;
            return AAP_PARSE_OK;
        }
        /* 04 00 04 00 58 00 01 00 ...: audio; other subtypes not understood */
        if (len < MIC_AUDIO_HEADER_SIZE || data[6] != 0x01 || data[7] != 0x00)
            return AAP_PARSE_UNKNOWN_OPCODE;
        result->type = AAP_PKT_TYPE_MIC_AUDIO;
        result->data.mic_audio.frames = data + MIC_AUDIO_HEADER_SIZE;
        result->data.mic_audio.len = len - MIC_AUDIO_HEADER_SIZE;
        return AAP_PARSE_OK;

    default:
        return AAP_PARSE_UNKNOWN_OPCODE;
    }
}

void aap_build_noise_control_cmd(NoiseControlMode mode, uint8_t *buffer)
{
    /* The modes are numbered as on the wire */
    uint8_t value = mode >= NOISE_CONTROL_OFF && mode <= NOISE_CONTROL_ADAPTIVE
                        ? (uint8_t)mode : NOISE_CONTROL_OFF;
    aap_build_control_cmd(AAP_CTRL_NOISE_CONTROL, &value, 1, buffer);
}

int aap_ca_speaking_from_level(uint8_t level)
{
    /* Seen while speaking: 01 02, then 03 0B 04 08 09 once quiet.
     * Same interpretation as LibrePods Android. */
    switch (level) {
    case 0x01:
    case 0x02:
        return 1;
    case 0x06:
    case 0x08:
    case 0x09:
        return 0;
    default:
        return -1;
    }
}

void aap_build_control_cmd(uint8_t id, const uint8_t *value, size_t value_len, uint8_t *buffer)
{
    /* 04 00 04 00 09 00 [id] [v0 v1 v2 v3] */
    memset(buffer, 0, AAP_CONTROL_CMD_SIZE);
    buffer[0] = AAP_HEADER_BYTE0;
    buffer[1] = AAP_HEADER_BYTE1;
    buffer[2] = AAP_HEADER_BYTE2;
    buffer[3] = AAP_HEADER_BYTE3;
    buffer[4] = AAP_OPCODE_CONTROL;
    buffer[6] = id;
    if (value_len > 4)
        value_len = 4;
    if (value_len > 0)
        memcpy(buffer + 7, value, value_len);
}

void aap_build_adaptive_level_cmd(int level, uint8_t *buffer)
{
    uint8_t value = (uint8_t)(level < 0 ? 0 : (level > 100 ? 100 : level));
    aap_build_control_cmd(AAP_CTRL_ADAPTIVE_LEVEL, &value, 1, buffer);
}

void aap_build_sleep_detection_msg(uint8_t msg_type, uint8_t value, uint8_t *buffer)
{
    const uint8_t msg[AAP_SLEEP_MSG_SIZE] = {
        0x04, 0x00, 0x04, 0x00, AAP_OPCODE_SLEEP_DETECTION, 0x00, 0x02, 0x00, msg_type, value,
    };
    memcpy(buffer, msg, sizeof(msg));
}

/* 04 00 04 00 44 00 04 00 02 00 03 [score] */
void aap_build_smart_routing_score(uint8_t score, uint8_t *buffer)
{
    const uint8_t msg[AAP_SMART_ROUTING_SCORE_SIZE] = {
        0x04, 0x00, 0x04, 0x00, AAP_OPCODE_SMART_ROUTING, 0x00, 0x04, 0x00,
        0x02, 0x00, 0x03, score,
    };
    memcpy(buffer, msg, sizeof(msg));
}

/* 04 00 04 00 44 00 0E 00 03 00 [state] 01 00 00 [time, LE] 00 00 00 00 */
void aap_build_smart_routing_state(uint8_t state, uint32_t unix_time, uint8_t *buffer)
{
    const uint8_t msg[AAP_SMART_ROUTING_STATE_SIZE] = {
        0x04, 0x00, 0x04, 0x00, AAP_OPCODE_SMART_ROUTING, 0x00, 0x0E, 0x00,
        0x03, 0x00, state, 0x01, 0x00, 0x00,
        unix_time & 0xFF, (unix_time >> 8) & 0xFF, (unix_time >> 16) & 0xFF, unix_time >> 24,
        0x00, 0x00, 0x00, 0x00,
    };
    memcpy(buffer, msg, sizeof(msg));
}

static bool put_address(const char *address, uint8_t *buffer)
{
    unsigned int b[6];
    char end;
    if (address == NULL ||
        sscanf(address, "%2x:%2x:%2x:%2x:%2x:%2x%c",
               &b[0], &b[1], &b[2], &b[3], &b[4], &b[5], &end) != 6)
        return false;
    for (int i = 0; i < 6; i++)
        buffer[i] = (uint8_t)b[5 - i];
    return true;
}

/* 04 00 04 00 14 00 [count] [address, reversed]... */
size_t aap_build_priority_list(const char *const *addresses, size_t count, uint8_t *buffer)
{
    if (count == 0 || count > AAP_PRIORITY_LIST_MAX_HOSTS)
        return 0;

    const uint8_t header[] = { 0x04, 0x00, 0x04, 0x00, AAP_OPCODE_PRIORITY_LIST, 0x00 };
    memcpy(buffer, header, sizeof(header));
    buffer[6] = (uint8_t)count;
    for (size_t i = 0; i < count; i++) {
        if (!put_address(addresses[i], buffer + 7 + i * 6))
            return 0;
    }
    return 7 + count * 6;
}

/* Up to 32 characters */
static uint8_t *put_text(uint8_t *at, const char *text)
{
    size_t len = strlen(text);
    *at++ = (uint8_t)(0x40 + len);
    memcpy(at, text, len);
    return at + len;
}

static uint8_t *put_score(uint8_t *at, bool recording)
{
    if (recording) {
        *at++ = 0x31;
        *at++ = AAP_SCORE_RECORDING & 0xFF;
        *at++ = AAP_SCORE_RECORDING >> 8;
    } else {
        *at++ = 0x30;
        *at++ = AAP_SCORE_IDLE;
    }
    return at;
}

/* 04 00 04 00 10 00 [address, reversed] [length, LE] 01 [OPACK dictionary];
 * the dictionary is written already, up to end */
static size_t finish_relay(const char *to, uint8_t *buffer, const uint8_t *end)
{
    const uint8_t header[] = { 0x04, 0x00, 0x04, 0x00, AAP_OPCODE_RELAY_TO, 0x00 };
    memcpy(buffer, header, sizeof(header));
    if (!put_address(to, buffer + 6))
        return 0;
    size_t len = (size_t)(end - buffer);
    buffer[12] = (uint8_t)(len - 14);
    buffer[13] = 0x00;
    buffer[14] = 0x01;
    return len;
}

size_t aap_build_relay_state(const char *to, const char *my_address, bool recording,
                             uint8_t *buffer)
{
    uint8_t parsed[6];
    if (!put_address(my_address, parsed))
        return 0;

    /* A Mac's own values, the only ones known to work */
    uint8_t *at = buffer + RELAY_HEADER_SIZE;
    *at++ = 0xE5;
    at = put_text(put_text(at, "playingApp"), recording ? "com.apple.QuickTimePlayerX" : "NA");
    at = put_text(put_text(at, "hostStreamingState"), recording ? "YES" : "NO");
    at = put_text(put_text(at, "btAddress"), my_address);
    at = put_text(put_text(at, "btName"), "Mac");
    at = put_score(put_text(at, "otherDeviceAudioCategory"), recording);
    return finish_relay(to, buffer, at);
}

size_t aap_build_relay_answer(const AapHandoverRequest *request, bool recording,
                              AapHandoverAnswer answer, uint8_t *buffer)
{
    uint8_t *at = buffer + RELAY_HEADER_SIZE;
    *at++ = 0xE3;
    at = put_score(put_text(at, "remotescore"), recording);
    at = put_text(at, "audioRoutingRequestID");
    memcpy(at, request->id, request->id_len);
    at = put_text(at + request->id_len, "audioRoutingHijackAnswer");
    *at++ = (uint8_t)(0x08 + answer);
    return finish_relay(request->address, buffer, at);
}

void aap_build_conv_awareness_cmd(bool enable, uint8_t *buffer)
{
    const uint8_t value = enable ? 0x01 : 0x02;
    aap_build_control_cmd(AAP_CTRL_CONV_AWARENESS, &value, 1, buffer);
}

void aap_build_listening_modes_cmd(uint8_t modes, uint8_t *buffer)
{
    aap_build_control_cmd(AAP_CTRL_LISTENING_MODES, &modes, 1, buffer);
}

void aap_debug_print_packet(const char *prefix, const uint8_t *data, size_t len)
{
    /* Raw packet dumps are verbose: only shown with G_MESSAGES_DEBUG set */
    if (len > 7 && data[0] == 0x04 && data[4] == AAP_OPCODE_MIC_STREAM && data[6] == 0x01)
        return;   /* Microphone audio: 30 packets a second */
    if (len > 4 && data[0] == 0x04 && data[4] == AAP_OPCODE_PROXIMITY_KEYS_RSP) {
        /* Debug logs get pasted in issues: never the IRK and encryption key */
        /* Only their types and sizes: 04 00 04 00 31 00 [count] [type] 00 [size] 00 [key]... */
        GString *types = g_string_new(NULL);
        for (size_t i = 7; i + 4 <= len; i += 4 + data[i + 2])
            g_string_append_printf(types, " 0x%02X(%u)", data[i], data[i + 2]);
        g_debug("%s: proximity keys, not shown:%s", prefix, types->str);
        g_string_free(types, TRUE);
        return;
    }
    if (len > 4 && data[0] == 0x04 && data[4] == AAP_OPCODE_METADATA) {
        /* Nor the serial numbers, after the name and model logged once parsed */
        g_debug("%s: metadata (%zu bytes, not shown)", prefix, len);
        return;
    }
    GString *hex = g_string_sized_new(3 * 64 + 32);
    for (size_t i = 0; i < len && i < 64; i++) {
        g_string_append_printf(hex, "%02X ", data[i]);
    }
    if (len > 64) {
        g_string_append_printf(hex, "... (%zu more bytes)", len - 64);
    }
    g_debug("%s: %s", prefix, hex->str);
    g_string_free(hex, TRUE);
}
