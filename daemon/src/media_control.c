/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2024 EarPort Contributors
 *
 * Media control via MPRIS D-Bus interface
 */

#include "media_control.h"
#include <gio/gio.h>
#include <string.h>

#define MPRIS_DBUS_NAME_PREFIX "org.mpris.MediaPlayer2."
#define MPRIS_DBUS_PATH "/org/mpris/MediaPlayer2"
#define MPRIS_PLAYER_INTERFACE "org.mpris.MediaPlayer2.Player"
#define DBUS_PROPERTIES_INTERFACE "org.freedesktop.DBus.Properties"

/* Players are called asynchronously, and a frozen one (e.g. a stuck
 * browser) must not hold the others back for long */
#define PLAYER_CALL_TIMEOUT_MS 2000

struct MediaControl {
    GDBusConnection *connection;
    EarPauseMode ear_pause_mode;

    /* Track which players we paused, by unique bus name: another instance
     * of the same app may take the well-known name meanwhile */
    GList *paused_players;     /* Unique names (strings) of the players we paused */
    GList *handoff_players;    /* Paused because another device took the AirPods */
    guint resume_count;        /* Resumes so far, to spot pauses that land after one */
    guint handoff_resumes;     /* The same for the other device's borrows */
    GCancellable *cancellable; /* Pending player calls, cancelled on free */

    /* Previous ear state for edge detection */
    bool prev_left_in_ear;
    bool prev_right_in_ear;
    bool prev_state_valid;

    /* Any MPRIS player starting to play */
    guint playback_subscription_id;
    /* Sender -> PlayerSeen, so that a repeated "Playing" is not a start, and
     * to know what plays here. Players that quit are dropped
     * (NameOwnerChanged). */
    GHashTable *players;
    guint64 changes;           /* Status changes so far, to order them */
    guint name_owner_subscription_id;
    MediaPlaybackStartedCallback playback_started_callback;
    MediaPausedForSleepCallback paused_for_sleep_callback;
    void *paused_for_sleep_user_data;
    void *playback_started_user_data;
};

typedef struct {
    bool playing;
    /* mc->changes at its last start and last status change; 0: before the
     * service started */
    guint64 started;
    guint64 changed;
} PlayerSeen;

static void on_player_properties_changed(GDBusConnection *connection G_GNUC_UNUSED,
                                         const gchar *sender_name,
                                         const gchar *object_path G_GNUC_UNUSED,
                                         const gchar *interface_name G_GNUC_UNUSED,
                                         const gchar *signal_name G_GNUC_UNUSED,
                                         GVariant *parameters,
                                         gpointer user_data)
{
    MediaControl *mc = user_data;
    GVariant *changed = NULL;
    const gchar *status = NULL;

    g_variant_get(parameters, "(&s@a{sv}@as)", NULL, &changed, NULL);
    if (g_variant_lookup(changed, "PlaybackStatus", "&s", &status)) {
        /* Players say "Playing" again when the audio route changes: only a
         * change to it is a start (a sender never seen counts as one) */
        PlayerSeen *player = g_hash_table_lookup(mc->players, sender_name);
        if (player == NULL) {
            player = g_new0(PlayerSeen, 1);
            g_hash_table_insert(mc->players, g_strdup(sender_name), player);
        }
        bool playing = g_strcmp0(status, "Playing") == 0;
        bool started = playing && !player->playing;
        player->playing = playing;
        player->changed = ++mc->changes;
        if (started)
            player->started = player->changed;
        if (started && mc->playback_started_callback != NULL)
            mc->playback_started_callback(mc->playback_started_user_data);
    }
    g_variant_unref(changed);
}

/* A player quit (its unique name lost its owner): it no longer plays */
static void on_name_owner_changed(GDBusConnection *connection G_GNUC_UNUSED,
                                  const gchar *sender_name G_GNUC_UNUSED,
                                  const gchar *object_path G_GNUC_UNUSED,
                                  const gchar *interface_name G_GNUC_UNUSED,
                                  const gchar *signal_name G_GNUC_UNUSED,
                                  GVariant *parameters,
                                  gpointer user_data)
{
    MediaControl *mc = user_data;
    const gchar *name, *new_owner;

    g_variant_get(parameters, "(&s&s&s)", &name, NULL, &new_owner);
    if (new_owner[0] == '\0')
        g_hash_table_remove(mc->players, name);
}

bool media_control_is_playing(MediaControl *mc)
{
    GHashTableIter iter;
    gpointer player;

    g_hash_table_iter_init(&iter, mc->players);
    while (g_hash_table_iter_next(&iter, NULL, &player)) {
        if (((PlayerSeen *)player)->playing)
            return true;
    }
    return false;
}

static void on_skip_done(GObject *source, GAsyncResult *res, gpointer user_data)
{
    char *player = user_data;
    GError *error = NULL;
    GVariant *reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), res, &error);

    if (reply != NULL) {
        g_variant_unref(reply);
    } else {
        if (!g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
            g_message("Failed to change the track of %s: %s", player, error->message);
        g_error_free(error);
    }
    g_free(player);
}

/* The player that started last among those playing, else the one whose
 * status changed last */
static bool skips_before(const PlayerSeen *a, const PlayerSeen *b)
{
    if (a->playing != b->playing)
        return a->playing;
    return a->playing ? a->started > b->started : a->changed > b->changed;
}

void media_control_skip(MediaControl *mc, bool next)
{
    if (mc == NULL)
        return;

    const char *player = NULL;
    const PlayerSeen *best = NULL;
    GHashTableIter iter;
    gpointer name, seen;
    g_hash_table_iter_init(&iter, mc->players);
    while (g_hash_table_iter_next(&iter, &name, &seen)) {
        if (best == NULL || skips_before(seen, best)) {
            player = name;
            best = seen;
        }
    }
    if (player == NULL) {
        g_message("Stem press: no media player to change the track of");
        return;
    }

    const char *method = next ? "Next" : "Previous";
    g_message("Stem press: %s on %s", method, player);
    g_dbus_connection_call(mc->connection, player, MPRIS_DBUS_PATH, MPRIS_PLAYER_INTERFACE,
                           method, NULL, NULL, G_DBUS_CALL_FLAGS_NONE, PLAYER_CALL_TIMEOUT_MS,
                           mc->cancellable, on_skip_done, g_strdup(player));
}

/* ============================================================================
 * Helper functions
 * ========================================================================== */

/* A pause in progress on one player */
typedef struct {
    MediaControl *mc;
    bool learn;                /* Only note its status, pause nothing */
    char *player;
    char *owner;               /* Unique name of the player's connection */
    guint resume_count;        /* mc->resume_count when the pause started */
    bool for_sleep;            /* Not resumed with the ears; rewound */
    bool for_handoff;          /* Not resumed with the ears either */
    guint handoff_resumes;     /* mc->handoff_resumes when the handoff pause started */
    int rewind_seconds;
} PauseOp;

static void pause_op_free(PauseOp *op)
{
    g_free(op->player);
    g_free(op->owner);
    g_free(op);
}

/* Whether a call failed because the MediaControl is gone (op/mc unusable) */
static bool call_cancelled(GError *error)
{
    return g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED);
}

static void player_call(MediaControl *mc, const char *player, const char *method,
                        GAsyncReadyCallback callback, gpointer user_data)
{
    g_dbus_connection_call(mc->connection, player, MPRIS_DBUS_PATH, MPRIS_PLAYER_INTERFACE,
                           method, NULL, NULL, G_DBUS_CALL_FLAGS_NONE,
                           PLAYER_CALL_TIMEOUT_MS, mc->cancellable, callback, user_data);
}

static void on_play_done(GObject *source, GAsyncResult *res, gpointer user_data)
{
    char *player = user_data;
    GError *error = NULL;
    GVariant *reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), res, &error);

    if (reply != NULL) {
        g_message("Resumed media player: %s", player);
        g_variant_unref(reply);
    } else {
        if (!call_cancelled(error))
            g_debug("Failed to play %s: %s", player, error->message);
        g_error_free(error);
    }
    g_free(player);
}

static void player_play(MediaControl *mc, const char *player)
{
    player_call(mc, player, "Play", on_play_done, g_strdup(player));
}

static void on_seek_done(GObject *source, GAsyncResult *res, gpointer user_data)
{
    char *player = user_data;
    GError *error = NULL;
    GVariant *reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), res, &error);

    if (reply != NULL) {
        g_message("Rewound media player: %s", player);
        g_variant_unref(reply);
    } else {
        if (!call_cancelled(error))
            g_message("Could not rewind %s: %s", player, error->message);
        g_error_free(error);
    }
    g_free(player);
}

static void on_pause_done(GObject *source, GAsyncResult *res, gpointer user_data)
{
    PauseOp *op = user_data;
    GError *error = NULL;
    GVariant *reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), res, &error);

    if (reply == NULL) {
        if (!call_cancelled(error))
            g_debug("Failed to pause %s: %s", op->player, error->message);
        g_error_free(error);
        pause_op_free(op);
        return;
    }
    g_variant_unref(reply);

    MediaControl *mc = op->mc;
    g_message("Paused media player: %s (%s)", op->player, op->owner);

    if (op->for_handoff) {
        /* The other device let go while the player was being paused */
        if (mc->handoff_resumes != op->handoff_resumes)
            player_play(mc, op->owner);
        else if (g_list_find_custom(mc->handoff_players, op->owner, (GCompareFunc)g_strcmp0) == NULL)
            mc->handoff_players = g_list_append(mc->handoff_players, g_strdup(op->owner));
        pause_op_free(op);
        return;
    }

    if (op->for_sleep) {
        /* Replay what was missed while falling asleep (offset in µs) */
        if (op->rewind_seconds > 0) {
            g_dbus_connection_call(mc->connection, op->owner, MPRIS_DBUS_PATH,
                                   MPRIS_PLAYER_INTERFACE, "Seek",
                                   g_variant_new("(x)", -(gint64)op->rewind_seconds * G_USEC_PER_SEC),
                                   NULL, G_DBUS_CALL_FLAGS_NONE, PLAYER_CALL_TIMEOUT_MS,
                                   mc->cancellable, on_seek_done, g_strdup(op->player));
        }
        if (mc->paused_for_sleep_callback != NULL)
            mc->paused_for_sleep_callback(op->player, mc->paused_for_sleep_user_data);
        pause_op_free(op);
        return;
    }

    if (mc->resume_count != op->resume_count) {
        /* The pods went back in while the player was being paused */
        player_play(mc, op->owner);
    } else if (g_list_find_custom(mc->paused_players, op->owner, (GCompareFunc)g_strcmp0) == NULL) {
        mc->paused_players = g_list_append(mc->paused_players, g_strdup(op->owner));
    }
    pause_op_free(op);
}

static void on_status_done(GObject *source, GAsyncResult *res, gpointer user_data)
{
    PauseOp *op = user_data;
    GError *error = NULL;
    GVariant *reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), res, &error);

    if (reply == NULL) {
        if (!call_cancelled(error))
            g_debug("Failed to get playback status from %s: %s", op->player, error->message);
        g_error_free(error);
        pause_op_free(op);
        return;
    }

    GVariant *status = NULL;
    g_variant_get(reply, "(v)", &status);
    bool playing = g_strcmp0(g_variant_get_string(status, NULL), "Playing") == 0;
    g_variant_unref(status);
    g_variant_unref(reply);

    if (op->learn) {
        /* What it announced meanwhile is newer */
        if (!g_hash_table_contains(op->mc->players, op->owner)) {
            PlayerSeen *player = g_new0(PlayerSeen, 1);
            player->playing = playing;
            g_hash_table_insert(op->mc->players, g_strdup(op->owner), player);
        }
        pause_op_free(op);
        return;
    }

    /* Only the players actually playing are paused, and later resumed */
    if (playing && (op->for_sleep ||
                    (op->for_handoff && op->mc->handoff_resumes == op->handoff_resumes) ||
                    (!op->for_handoff && op->mc->resume_count == op->resume_count)))
        player_call(op->mc, op->owner, "Pause", on_pause_done, op);
    else
        pause_op_free(op);
}

static void on_owner_done(GObject *source, GAsyncResult *res, gpointer user_data)
{
    PauseOp *op = user_data;
    GError *error = NULL;
    GVariant *reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), res, &error);

    if (reply == NULL) {
        if (!call_cancelled(error))
            g_debug("Failed to get the owner of %s: %s", op->player, error->message);
        g_error_free(error);
        pause_op_free(op);
        return;
    }
    g_variant_get(reply, "(s)", &op->owner);
    g_variant_unref(reply);

    /* From now on, only this connection: the one paused is the one resumed */
    MediaControl *mc = op->mc;
    g_dbus_connection_call(mc->connection, op->owner, MPRIS_DBUS_PATH, DBUS_PROPERTIES_INTERFACE,
                           "Get", g_variant_new("(ss)", MPRIS_PLAYER_INTERFACE, "PlaybackStatus"),
                           G_VARIANT_TYPE("(v)"), G_DBUS_CALL_FLAGS_NONE,
                           PLAYER_CALL_TIMEOUT_MS, mc->cancellable, on_status_done, op);
}

/* What to do with the players found playing */
typedef struct {
    MediaControl *mc;
    bool learn;
    bool for_sleep;
    bool for_handoff;
    guint handoff_resumes;
    int rewind_seconds;
} PauseRequest;

static void on_list_names_done(GObject *source, GAsyncResult *res, gpointer user_data)
{
    PauseRequest *request = user_data;
    MediaControl *mc = request->mc;
    GError *error = NULL;
    GVariant *reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), res, &error);

    if (reply == NULL) {
        if (!call_cancelled(error))
            g_warning("Failed to list D-Bus names: %s", error->message);
        g_error_free(error);
        g_free(request);
        return;
    }

    GVariantIter *iter;
    const gchar *name;
    g_variant_get(reply, "(as)", &iter);
    while (g_variant_iter_loop(iter, "&s", &name)) {
        if (!g_str_has_prefix(name, MPRIS_DBUS_NAME_PREFIX))
            continue;

        PauseOp *op = g_new0(PauseOp, 1);
        op->mc = mc;
        op->player = g_strdup(name);
        op->resume_count = mc->resume_count;
        op->learn = request->learn;
        op->for_sleep = request->for_sleep;
        op->for_handoff = request->for_handoff;
        op->handoff_resumes = request->handoff_resumes;
        op->rewind_seconds = request->rewind_seconds;
        g_dbus_connection_call(mc->connection, "org.freedesktop.DBus", "/org/freedesktop/DBus",
                               "org.freedesktop.DBus", "GetNameOwner", g_variant_new("(s)", name),
                               G_VARIANT_TYPE("(s)"), G_DBUS_CALL_FLAGS_NONE,
                               PLAYER_CALL_TIMEOUT_MS, mc->cancellable, on_owner_done, op);
    }
    g_variant_iter_free(iter);
    g_variant_unref(reply);
    g_free(request);
}

static void for_each_player(PauseRequest *request)
{
    MediaControl *mc = request->mc;
    g_dbus_connection_call(mc->connection, "org.freedesktop.DBus", "/org/freedesktop/DBus",
                           "org.freedesktop.DBus", "ListNames", NULL, G_VARIANT_TYPE("(as)"),
                           G_DBUS_CALL_FLAGS_NONE, PLAYER_CALL_TIMEOUT_MS, mc->cancellable,
                           on_list_names_done, request);
}

static void pause_playing(MediaControl *mc, bool for_sleep, int rewind_seconds)
{
    PauseRequest *request = g_new0(PauseRequest, 1);
    request->mc = mc;
    request->for_sleep = for_sleep;
    request->rewind_seconds = rewind_seconds;
    for_each_player(request);
}

/* ============================================================================
 * Public API
 * ========================================================================== */

MediaControl *media_control_new(void)
{
    MediaControl *mc = g_new0(MediaControl, 1);
    GError *error = NULL;

    mc->connection = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, &error);
    if (error != NULL) {
        g_warning("Failed to connect to session bus: %s", error->message);
        g_error_free(error);
        g_free(mc);
        return NULL;
    }

    mc->ear_pause_mode = EAR_PAUSE_ONE_OUT;  /* Default: pause when one pod is removed */
    mc->cancellable = g_cancellable_new();
    mc->paused_players = NULL;
    mc->prev_state_valid = false;
    mc->players = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);

    mc->playback_subscription_id = g_dbus_connection_signal_subscribe(
        mc->connection,
        NULL,
        DBUS_PROPERTIES_INTERFACE,
        "PropertiesChanged",
        MPRIS_DBUS_PATH,
        MPRIS_PLAYER_INTERFACE,
        G_DBUS_SIGNAL_FLAGS_NONE,
        on_player_properties_changed,
        mc,
        NULL);
    mc->name_owner_subscription_id = g_dbus_connection_signal_subscribe(
        mc->connection, "org.freedesktop.DBus", "org.freedesktop.DBus", "NameOwnerChanged",
        "/org/freedesktop/DBus", NULL, G_DBUS_SIGNAL_FLAGS_NONE, on_name_owner_changed, mc,
        NULL);

    /* The players already there: they tell only their changes */
    PauseRequest *request = g_new0(PauseRequest, 1);
    request->mc = mc;
    request->learn = true;
    for_each_player(request);

    return mc;
}

void media_control_free(MediaControl *mc)
{
    if (mc == NULL) {
        return;
    }

    /* Pending calls must not reach the freed MediaControl */
    g_cancellable_cancel(mc->cancellable);
    g_object_unref(mc->cancellable);

    /* Free paused players list */
    g_list_free_full(mc->paused_players, g_free);
    g_list_free_full(mc->handoff_players, g_free);
    g_hash_table_unref(mc->players);

    if (mc->connection) {
        if (mc->playback_subscription_id > 0)
            g_dbus_connection_signal_unsubscribe(mc->connection, mc->playback_subscription_id);
        if (mc->name_owner_subscription_id > 0)
            g_dbus_connection_signal_unsubscribe(mc->connection, mc->name_owner_subscription_id);
        g_object_unref(mc->connection);
    }

    g_free(mc);
}

void media_control_set_playback_started_callback(MediaControl *mc,
                                                 MediaPlaybackStartedCallback callback,
                                                 void *user_data)
{
    if (mc == NULL)
        return;
    mc->playback_started_callback = callback;
    mc->playback_started_user_data = user_data;
}

void media_control_set_ear_pause_mode(MediaControl *mc, EarPauseMode mode)
{
    if (mc != NULL) {
        mc->ear_pause_mode = mode;
        g_message("Ear pause mode set to: %d", mode);
    }
}

void media_control_on_ear_detection_changed(MediaControl *mc,
                                            bool left_in_ear,
                                            bool right_in_ear)
{
    if (mc == NULL || mc->ear_pause_mode == EAR_PAUSE_DISABLED) {
        return;
    }

    bool should_pause = false;
    bool should_resume = false;

    /* Calculate current state based on mode */
    bool pods_out = false;
    bool pods_in = false;

    switch (mc->ear_pause_mode) {
    case EAR_PAUSE_ONE_OUT:
        /* Pause if at least one pod is removed */
        pods_out = !left_in_ear || !right_in_ear;
        pods_in = left_in_ear && right_in_ear;
        break;

    case EAR_PAUSE_BOTH_OUT:
        /* Pause only if both pods are removed */
        pods_out = !left_in_ear && !right_in_ear;
        pods_in = left_in_ear || right_in_ear;
        break;

    default:
        return;
    }

    /* Detect transitions (edge detection) */
    if (mc->prev_state_valid) {
        bool prev_pods_out = false;

        switch (mc->ear_pause_mode) {
        case EAR_PAUSE_ONE_OUT:
            prev_pods_out = !mc->prev_left_in_ear || !mc->prev_right_in_ear;
            break;
        case EAR_PAUSE_BOTH_OUT:
            prev_pods_out = !mc->prev_left_in_ear && !mc->prev_right_in_ear;
            break;
        default:
            break;
        }

        /* Transition from in-ear to out-of-ear: pause */
        if (!prev_pods_out && pods_out) {
            should_pause = true;
        }

        /* Transition from out-of-ear to in-ear: resume */
        if (prev_pods_out && pods_in) {
            should_resume = true;
        }
    }

    /* Update previous state */
    mc->prev_left_in_ear = left_in_ear;
    mc->prev_right_in_ear = right_in_ear;
    mc->prev_state_valid = true;

    /* Execute actions */
    if (should_pause) {
        g_message("Ear detection: pods removed, pausing media");
        media_control_pause_all(mc);
    } else if (should_resume) {
        g_message("Ear detection: pods inserted, resuming media");
        media_control_resume(mc);
    }
}

void media_control_pause_all(MediaControl *mc)
{
    if (mc == NULL || mc->connection == NULL) {
        return;
    }

    /* Forget the players paused last time: this is a new pause */
    g_list_free_full(mc->paused_players, g_free);
    mc->paused_players = NULL;

    /* Then pause the players playing, and remember them */
    pause_playing(mc, false, 0);
}

void media_control_set_paused_for_sleep_callback(MediaControl *mc,
                                                 MediaPausedForSleepCallback callback,
                                                 void *user_data)
{
    if (mc == NULL)
        return;
    mc->paused_for_sleep_callback = callback;
    mc->paused_for_sleep_user_data = user_data;
}

void media_control_pause_for_handoff(MediaControl *mc)
{
    if (mc == NULL || mc->connection == NULL)
        return;

    /* A new handoff: the players to resume are the ones paused now */
    g_list_free_full(mc->handoff_players, g_free);
    mc->handoff_players = NULL;

    PauseRequest *request = g_new0(PauseRequest, 1);
    request->mc = mc;
    request->for_handoff = true;
    request->handoff_resumes = mc->handoff_resumes;
    for_each_player(request);
}

void media_control_resume_handoff(MediaControl *mc)
{
    if (mc == NULL || mc->connection == NULL)
        return;

    /* Pauses still in flight will resume their player themselves */
    mc->handoff_resumes++;
    for (GList *l = mc->handoff_players; l != NULL; l = l->next) {
        g_message("Resuming media player: %s", (const char *)l->data);
        player_play(mc, l->data);
    }
    g_list_free_full(mc->handoff_players, g_free);
    mc->handoff_players = NULL;
}

void media_control_pause_for_sleep(MediaControl *mc, int rewind_seconds)
{
    if (mc == NULL || mc->connection == NULL)
        return;
    pause_playing(mc, true, rewind_seconds);
}

void media_control_resume(MediaControl *mc)
{
    if (mc == NULL || mc->connection == NULL) {
        return;
    }

    /* Pauses still in flight will resume their player themselves */
    mc->resume_count++;

    /* Resume only players that we paused */
    for (GList *l = mc->paused_players; l != NULL; l = l->next) {
        player_play(mc, l->data);
    }

    /* Clear the paused list */
    g_list_free_full(mc->paused_players, g_free);
    mc->paused_players = NULL;
}

void media_control_session_ended(MediaControl *mc)
{
    if (mc == NULL)
        return;

    /* Otherwise the first ear state of the next session reads as a change */
    mc->prev_state_valid = false;
    g_list_free_full(mc->paused_players, g_free);
    mc->paused_players = NULL;
}
