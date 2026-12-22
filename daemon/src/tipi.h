/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2024 EarPort Contributors
 *
 * Sharing the AirPods with an Apple device, like a Mac (once they take this
 * computer for one, see apple_identity.h). The AirPods only keep two hosts
 * together when one of them listed both; when the primary pod changes they
 * keep the host playing and drop the other, which has to come back by
 * itself. So:
 * - another device connected: list this computer and it, the one playing
 *   first, again when that changes or when the AirPods forget it;
 * - playback starts here: tell the AirPods this computer plays;
 * - dropped when the primary pod came out, the other one still worn,
 *   while another device played: connect again shortly, as an iPhone does.
 *   Not when another device takes them otherwise: the user chose it;
 * - alone after connecting: back from their case, the AirPods forgot the
 *   pair and may come to this computer first; another device only comes in
 *   while they are free (sending the list does not bring it). Reconnect
 *   once, whether one is around or not (the user turned switching on), but
 *   not if something already plays here; not again until the AirPods leave
 *   by themselves or the other device is seen;
 * - the HD microphone records: tell the other device, which then asks before
 *   taking them, and refuse;
 * - another device wanted them all the same: it gets no
 *   sound, even once the recording is over, until this computer's link
 *   drops. The recording goes on; reconnect after it, once nothing plays
 *   here (the sound would move to the speakers meanwhile).
 * Sending and connecting are left to the callbacks.
 */

#ifndef TIPI_H
#define TIPI_H

#include <glib.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aap_protocol.h"

typedef struct {
    /* Send a packet to the AirPods; false when not connected */
    bool (*send)(const uint8_t *data, size_t len, void *user_data);
    /* Connect the AirPods again */
    void (*reconnect)(void *user_data);
    /* Connecting them again after a drop, until the link opens or the
     * attempts give up (optional) */
    void (*reconnecting)(bool reconnecting, void *user_data);
    /* Disconnect and connect them, so that they read this computer's
     * identity again */
    void (*relink)(void *user_data);
    /* Whether a player plays here (optional) */
    bool (*playing)(void *user_data);
} TipiCallbacks;

typedef struct Tipi Tipi;

Tipi *tipi_new(const TipiCallbacks *callbacks, void *user_data);
void tipi_free(Tipi *tipi);

void tipi_set_enabled(Tipi *tipi, bool enabled);

/* The link to the AirPods opened: a new session; call once it is
 * announced, the end of a reconnection follows */
void tipi_link_opened(Tipi *tipi);

/* The hosts table, with this computer's address (empty when unknown) */
void tipi_hosts_changed(Tipi *tipi, const AapHosts *hosts, const char *my_address);

/* Ear detection, as the AirPods report it (primary and secondary pod) */
void tipi_ear_changed(Tipi *tipi, bool primary_in, bool secondary_in, bool in_case);

/* A player started playing here */
void tipi_playback_started(Tipi *tipi);

/* The source the AirPods play from: "computer", "other" or "none" (NULL
 * once the link closed) */
void tipi_source_changed(Tipi *tipi, const char *source);

/* The link closed; left: by the AirPods (closed, or lost: they stop
 * answering when a third device comes in), not by this computer */
void tipi_link_closed(Tipi *tipi, bool left);

/* An application records from the AirPods (HD microphone): no reconnection
 * for being alone meanwhile */
void tipi_set_recording(Tipi *tipi, bool recording);

/* The other device asks for the AirPods */
void tipi_handover_requested(Tipi *tipi, const AapHandoverRequest *request);

/* The AirPods asked to stop the HD microphone, for another device */
void tipi_mic_wanted(Tipi *tipi);

#endif /* TIPI_H */
