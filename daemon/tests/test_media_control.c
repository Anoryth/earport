/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2024 EarPort Contributors
 *
 * Pause/resume on ear detection, against fake MPRIS players on a private
 * bus. Each fake player answers from its own thread, so that a slow or
 * frozen one can be simulated.
 */

#include <gio/gio.h>

#include "media_control.h"
#include "test_wait.h"

#define MPRIS_PATH "/org/mpris/MediaPlayer2"
#define PLAYER_INTERFACE "org.mpris.MediaPlayer2.Player"

static GTestDBus *test_bus;

/* ============================================================================
 * Fake MPRIS player
 * ========================================================================== */

static const char player_xml[] =
    "<node>"
    "  <interface name='org.mpris.MediaPlayer2.Player'>"
    "    <method name='Play'/>"
    "    <method name='Pause'/>"
    "    <method name='Next'/>"
    "    <method name='Previous'/>"
    "    <method name='Seek'><arg name='Offset' type='x' direction='in'/></method>"
    "    <property name='PlaybackStatus' type='s' access='read'/>"
    "  </interface>"
    "</node>";

typedef struct {
    char *name;
    GThread *thread;
    GMainContext *context;
    GMainLoop *loop;
    GDBusConnection *connection;

    GMutex lock;
    GCond ready_cond;
    bool ready;
    char *status;                /* "Playing", "Paused", "Stopped" */
    int plays;
    int pauses;
    int nexts;
    int previouses;
    gint64 seek_offset;
    guint delay_ms;              /* Answer this late (0: at once) */
} FakePlayer;

static void set_status(FakePlayer *p, const char *status)
{
    g_mutex_lock(&p->lock);
    g_free(p->status);
    p->status = g_strdup(status);
    g_mutex_unlock(&p->lock);
}

static char *get_status(FakePlayer *p)
{
    g_mutex_lock(&p->lock);
    char *status = g_strdup(p->status);
    g_mutex_unlock(&p->lock);
    return status;
}

static void on_player_method(GDBusConnection *connection, const char *sender, const char *path,
                             const char *interface, const char *method, GVariant *parameters,
                             GDBusMethodInvocation *invocation, gpointer user_data)
{
    (void)connection;
    (void)sender;
    (void)path;
    (void)interface;
    FakePlayer *p = user_data;

    if (p->delay_ms > 0)
        g_usleep(p->delay_ms * 1000);

    g_mutex_lock(&p->lock);
    if (g_strcmp0(method, "Seek") == 0) {
        g_variant_get(parameters, "(x)", &p->seek_offset);
    } else if (g_strcmp0(method, "Next") == 0) {
        p->nexts++;
    } else if (g_strcmp0(method, "Previous") == 0) {
        p->previouses++;
    } else if (g_strcmp0(method, "Play") == 0) {
        p->plays++;
        g_free(p->status);
        p->status = g_strdup("Playing");
    } else {
        p->pauses++;
        g_free(p->status);
        p->status = g_strdup("Paused");
    }
    g_mutex_unlock(&p->lock);
    g_dbus_method_invocation_return_value(invocation, NULL);
}

static GVariant *on_player_get_property(GDBusConnection *connection, const char *sender,
                                        const char *path, const char *interface,
                                        const char *property, GError **error, gpointer user_data)
{
    (void)connection;
    (void)sender;
    (void)path;
    (void)interface;
    (void)property;
    (void)error;
    FakePlayer *p = user_data;
    if (p->delay_ms > 0)
        g_usleep(p->delay_ms * 1000);
    g_autofree char *status = get_status(p);
    return g_variant_new_string(status);
}

static const GDBusInterfaceVTable player_vtable = {
    .method_call = on_player_method,
    .get_property = on_player_get_property,
};

static void on_player_name_acquired(GDBusConnection *connection, const char *name,
                                    gpointer user_data)
{
    (void)connection;
    (void)name;
    FakePlayer *p = user_data;
    g_mutex_lock(&p->lock);
    p->ready = true;
    g_cond_signal(&p->ready_cond);
    g_mutex_unlock(&p->lock);
}

static gpointer player_thread(gpointer user_data)
{
    FakePlayer *p = user_data;
    g_main_context_push_thread_default(p->context);

    p->connection = g_dbus_connection_new_for_address_sync(
        g_test_dbus_get_bus_address(test_bus),
        G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT | G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION,
        NULL, NULL, NULL);
    g_assert_nonnull(p->connection);

    GDBusNodeInfo *info = g_dbus_node_info_new_for_xml(player_xml, NULL);
    g_dbus_connection_register_object(p->connection, MPRIS_PATH, info->interfaces[0],
                                      &player_vtable, p, NULL, NULL);
    g_dbus_node_info_unref(info);
    guint owner = g_bus_own_name_on_connection(p->connection, p->name, G_BUS_NAME_OWNER_FLAGS_NONE,
                                               on_player_name_acquired, NULL, p, NULL);

    g_main_loop_run(p->loop);

    g_bus_unown_name(owner);
    g_dbus_connection_flush_sync(p->connection, NULL, NULL);
    g_object_unref(p->connection);
    g_main_context_pop_thread_default(p->context);
    return NULL;
}

static FakePlayer *fake_player_new_delayed(const char *id, const char *status, guint delay_ms)
{
    FakePlayer *p = g_new0(FakePlayer, 1);
    p->delay_ms = delay_ms;
    p->name = g_strdup_printf("org.mpris.MediaPlayer2.%s", id);
    p->status = g_strdup(status);
    p->context = g_main_context_new();
    p->loop = g_main_loop_new(p->context, FALSE);
    g_mutex_init(&p->lock);
    g_cond_init(&p->ready_cond);
    p->thread = g_thread_new(id, player_thread, p);

    g_mutex_lock(&p->lock);
    while (!p->ready)
        g_cond_wait(&p->ready_cond, &p->lock);
    g_mutex_unlock(&p->lock);
    return p;
}

static FakePlayer *fake_player_new(const char *id, const char *status)
{
    return fake_player_new_delayed(id, status, 0);
}

/* The player quits: it leaves the bus, its counts stay readable */
static void fake_player_stop(FakePlayer *p)
{
    if (p->thread == NULL)
        return;
    g_main_loop_quit(p->loop);
    g_thread_join(p->thread);
    p->thread = NULL;
}

static void fake_player_free(FakePlayer *p)
{
    fake_player_stop(p);
    g_main_loop_unref(p->loop);
    g_main_context_unref(p->context);
    g_mutex_clear(&p->lock);
    g_cond_clear(&p->ready_cond);
    g_free(p->status);
    g_free(p->name);
    g_free(p);
}

/* The player changes its status and tells it, as real players do; with_volume:
 * another property changes in the same signal */
static void fake_player_announce(FakePlayer *p, const char *status, bool with_volume)
{
    set_status(p, status);
    GVariantBuilder changed;
    g_variant_builder_init(&changed, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&changed, "{sv}", "PlaybackStatus", g_variant_new_string(status));
    if (with_volume)
        g_variant_builder_add(&changed, "{sv}", "Volume", g_variant_new_double(0.5));
    g_dbus_connection_emit_signal(p->connection, NULL, MPRIS_PATH, "org.freedesktop.DBus.Properties",
                                  "PropertiesChanged",
                                  g_variant_new("(sa{sv}as)", PLAYER_INTERFACE, &changed, NULL),
                                  NULL);
}

static void fake_player_start(FakePlayer *p)
{
    fake_player_announce(p, "Playing", false);
}

static int plays(FakePlayer *p)
{
    g_mutex_lock(&p->lock);
    int n = p->plays;
    g_mutex_unlock(&p->lock);
    return n;
}

static int pauses(FakePlayer *p)
{
    g_mutex_lock(&p->lock);
    int n = p->pauses;
    g_mutex_unlock(&p->lock);
    return n;
}

/* ============================================================================
 * Tests
 * ========================================================================== */

static gboolean set_flag(gpointer user_data)
{
    *(bool *)user_data = true;
    return G_SOURCE_REMOVE;
}

static void run_for(guint ms)
{
    bool done = false;
    g_timeout_add(ms, set_flag, &done);
    while (!done)
        g_main_context_iteration(NULL, TRUE);
}

/* The pods move, and the players have time to answer */
static void ears(MediaControl *mc, bool left, bool right)
{
    media_control_on_ear_detection_changed(mc, left, right);
    run_for(50);
}

static void test_one_out(void)
{
    FakePlayer *player = fake_player_new("one", "Playing");
    MediaControl *mc = media_control_new();

    ears(mc, true, true);
    ears(mc, false, true);
    g_assert_cmpint(pauses(player), ==, 1);

    ears(mc, true, true);
    g_assert_cmpint(plays(player), ==, 1);

    media_control_free(mc);
    fake_player_free(player);
}

/* A player the user had paused stays paused */
static void test_resumes_only_what_it_paused(void)
{
    FakePlayer *music = fake_player_new("music", "Playing");
    FakePlayer *video = fake_player_new("video", "Paused");
    MediaControl *mc = media_control_new();

    ears(mc, true, true);
    ears(mc, true, false);
    ears(mc, true, true);

    g_assert_cmpint(pauses(music), ==, 1);
    g_assert_cmpint(plays(music), ==, 1);
    g_assert_cmpint(pauses(video), ==, 0);
    g_assert_cmpint(plays(video), ==, 0);

    media_control_free(mc);
    fake_player_free(video);
    fake_player_free(music);
}

static void test_both_out(void)
{
    FakePlayer *player = fake_player_new("both", "Playing");
    MediaControl *mc = media_control_new();
    media_control_set_ear_pause_mode(mc, EAR_PAUSE_BOTH_OUT);

    ears(mc, true, true);
    ears(mc, false, true);
    g_assert_cmpint(pauses(player), ==, 0);

    ears(mc, false, false);
    g_assert_cmpint(pauses(player), ==, 1);

    /* One back in is enough to listen again */
    ears(mc, false, true);
    g_assert_cmpint(plays(player), ==, 1);

    media_control_free(mc);
    fake_player_free(player);
}

static void test_disabled(void)
{
    FakePlayer *player = fake_player_new("disabled", "Playing");
    MediaControl *mc = media_control_new();
    media_control_set_ear_pause_mode(mc, EAR_PAUSE_DISABLED);

    ears(mc, true, true);
    ears(mc, false, false);
    ears(mc, true, true);
    g_assert_cmpint(pauses(player), ==, 0);
    g_assert_cmpint(plays(player), ==, 0);

    media_control_free(mc);
    fake_player_free(player);
}

/* Only changes count: AirPods connecting with a pod out don't pause */
static void test_first_state_is_not_a_change(void)
{
    FakePlayer *player = fake_player_new("first", "Playing");
    MediaControl *mc = media_control_new();

    ears(mc, false, true);
    g_assert_cmpint(pauses(player), ==, 0);

    media_control_free(mc);
    fake_player_free(player);
}

/* A new session doesn't continue the last one: AirPods that left in the
 * ears and come back in their case pause nothing, and what was paused
 * before is not resumed */
static void test_session_ended(void)
{
    FakePlayer *player = fake_player_new("session", "Playing");
    MediaControl *mc = media_control_new();

    ears(mc, true, true);
    media_control_session_ended(mc);
    ears(mc, false, false);
    g_assert_cmpint(pauses(player), ==, 0);

    ears(mc, true, true);
    ears(mc, false, true);
    g_assert_cmpint(pauses(player), ==, 1);
    media_control_session_ended(mc);
    ears(mc, false, true);
    ears(mc, true, true);
    g_assert_cmpint(plays(player), ==, 0);

    media_control_free(mc);
    fake_player_free(player);
}

/* Taken out again after the user resumed by hand: paused again */
static void test_pause_after_manual_resume(void)
{
    FakePlayer *player = fake_player_new("manual", "Playing");
    MediaControl *mc = media_control_new();

    ears(mc, true, true);
    ears(mc, false, true);
    set_status(player, "Playing");  /* Resumed by hand, pod still out */
    ears(mc, true, true);
    ears(mc, false, true);
    g_assert_cmpint(pauses(player), ==, 2);

    media_control_free(mc);
    fake_player_free(player);
}

static void on_playback_started(void *user_data)
{
    (*(int *)user_data)++;
}

static void test_playback_started(void)
{
    FakePlayer *player = fake_player_new("started", "Stopped");
    MediaControl *mc = media_control_new();
    int started = 0;
    media_control_set_playback_started_callback(mc, on_playback_started, &started);

    fake_player_start(player);
    WAIT_FOR(started >= 1);
    g_assert_cmpint(started, ==, 1);

    media_control_free(mc);
    fake_player_free(player);
}

/* Players say "Playing" again when the audio route changes: only a change
 * to "Playing" is a start, or the AirPods are taken back from the phone */
static void test_playing_again_is_not_a_start(void)
{
    FakePlayer *player = fake_player_new("again", "Stopped");
    MediaControl *mc = media_control_new();
    int started = 0;
    media_control_set_playback_started_callback(mc, on_playback_started, &started);

    fake_player_announce(player, "Playing", false);
    WAIT_FOR(started >= 1);

    fake_player_announce(player, "Playing", true);
    run_for(100);
    g_assert_cmpint(started, ==, 1);

    fake_player_announce(player, "Paused", false);
    fake_player_announce(player, "Playing", false);
    WAIT_FOR(started >= 2);
    run_for(100);
    g_assert_cmpint(started, ==, 2);

    media_control_free(mc);
    fake_player_free(player);
}

/* Something plays here until it pauses, or quits while playing */
static void test_is_playing(void)
{
    FakePlayer *player = fake_player_new("is-playing", "Stopped");
    MediaControl *mc = media_control_new();
    int started = 0;
    media_control_set_playback_started_callback(mc, on_playback_started, &started);
    g_assert_false(media_control_is_playing(mc));

    fake_player_start(player);
    WAIT_FOR(media_control_is_playing(mc));
    fake_player_announce(player, "Paused", false);
    WAIT_FOR(!media_control_is_playing(mc));

    fake_player_start(player);
    WAIT_FOR(media_control_is_playing(mc));
    fake_player_stop(player);
    WAIT_FOR(!media_control_is_playing(mc));

    media_control_free(mc);
    fake_player_free(player);
}

static int skips(FakePlayer *p, bool next)
{
    g_mutex_lock(&p->lock);
    int n = next ? p->nexts : p->previouses;
    g_mutex_unlock(&p->lock);
    return n;
}

/* Stem presses change the track of the player that plays, else of the last
 * one used; nothing known: nothing happens */
static void test_skip(void)
{
    FakePlayer *music = fake_player_new("skip-music", "Stopped");
    FakePlayer *video = fake_player_new("skip-video", "Stopped");
    MediaControl *mc = media_control_new();

    media_control_skip(mc, true);
    run_for(100);
    g_assert_cmpint(skips(music, true) + skips(video, true), ==, 0);

    fake_player_start(music);
    WAIT_FOR(media_control_is_playing(mc));
    fake_player_announce(video, "Paused", false);
    run_for(100);
    media_control_skip(mc, true);
    WAIT_FOR(skips(music, true) == 1);
    g_assert_cmpint(skips(video, true), ==, 0);

    /* Nothing plays: the video changed last */
    fake_player_announce(music, "Paused", false);
    WAIT_FOR(!media_control_is_playing(mc));
    fake_player_announce(video, "Paused", false);
    run_for(100);
    media_control_skip(mc, false);
    WAIT_FOR(skips(video, false) == 1);
    g_assert_cmpint(skips(music, false), ==, 0);

    media_control_free(mc);
    fake_player_free(video);
    fake_player_free(music);
}

/* Several players play (a video over the music): the track changes on the one
 * that started last, whichever it is */
static void test_skip_latest_started(void)
{
    FakePlayer *players[3];
    MediaControl *mc = media_control_new();
    int started = 0;
    media_control_set_playback_started_callback(mc, on_playback_started, &started);

    for (int i = 0; i < 3; i++) {
        g_autofree char *id = g_strdup_printf("latest%d", i);
        players[i] = fake_player_new(id, "Stopped");
        fake_player_start(players[i]);
        WAIT_FOR(started == i + 1);
    }
    for (int i = 0; i < 3; i++) {
        fake_player_announce(players[i], "Paused", false);
        fake_player_start(players[i]);
        WAIT_FOR(started == 4 + i);
        media_control_skip(mc, true);
        WAIT_FOR(skips(players[i], true) == 1);
        for (int j = 0; j < 3; j++)
            g_assert_cmpint(skips(players[j], true), ==, j <= i ? 1 : 0);
    }

    media_control_free(mc);
    for (int i = 0; i < 3; i++)
        fake_player_free(players[i]);
}

/* The music played before the service started: its track changes too, and
 * finding it playing is not a start */
static void test_skip_player_from_before(void)
{
    FakePlayer *music = fake_player_new("before", "Playing");
    MediaControl *mc = media_control_new();
    int started = 0;
    media_control_set_playback_started_callback(mc, on_playback_started, &started);

    WAIT_FOR(media_control_is_playing(mc));
    media_control_skip(mc, true);
    WAIT_FOR(skips(music, true) == 1);
    g_assert_cmpint(skips(music, true), ==, 1);
    g_assert_cmpint(started, ==, 0);

    media_control_free(mc);
    fake_player_free(music);
}

/* A frozen player must not hold the daemon nor the other players */
static void test_frozen_player(void)
{
    FakePlayer *frozen = fake_player_new_delayed("frozen", "Playing", 2500);
    FakePlayer *music = fake_player_new("music2", "Playing");
    MediaControl *mc = media_control_new();

    media_control_on_ear_detection_changed(mc, true, true);
    gint64 start = g_get_monotonic_time();
    media_control_on_ear_detection_changed(mc, false, true);
    g_assert_cmpint(g_get_monotonic_time() - start, <, 50 * 1000);

    run_for(200);
    WAIT_FOR(pauses(music) >= 1);
    g_assert_cmpint(pauses(music), ==, 1);

    media_control_free(mc);
    fake_player_free(music);
    fake_player_free(frozen);
}

/* Pod out and back in before the player has paused: it ends up playing */
static void test_back_in_during_pause(void)
{
    FakePlayer *slow = fake_player_new("slow", "Playing");
    MediaControl *mc = media_control_new();
    run_for(50);  /* Its status is asked for at the start */
    slow->delay_ms = 150;

    media_control_on_ear_detection_changed(mc, true, true);
    media_control_on_ear_detection_changed(mc, false, true);
    run_for(200);  /* Status read, pause sent but not answered yet */
    media_control_on_ear_detection_changed(mc, true, true);
    run_for(600);

    g_assert_cmpint(pauses(slow), ==, 1);
    g_assert_cmpint(plays(slow), ==, 1);
    g_autofree char *status = get_status(slow);
    g_assert_cmpstr(status, ==, "Playing");

    media_control_free(mc);
    fake_player_free(slow);
}

/* Another device borrowed the AirPods: paused, then resumed; the ears do
 * not resume it meanwhile */
static void test_handoff(void)
{
    FakePlayer *player = fake_player_new("borrowed", "Playing");
    MediaControl *mc = media_control_new();

    media_control_pause_for_handoff(mc);
    run_for(200);
    WAIT_FOR(pauses(player) >= 1);
    g_assert_cmpint(pauses(player), ==, 1);
    media_control_on_ear_detection_changed(mc, true, true);
    run_for(100);
    g_assert_cmpint(plays(player), ==, 0);

    media_control_resume_handoff(mc);
    run_for(200);
    WAIT_FOR(plays(player) >= 1);
    g_assert_cmpint(plays(player), ==, 1);
    g_autofree char *status = get_status(player);
    g_assert_cmpstr(status, ==, "Playing");

    media_control_free(mc);
    fake_player_free(player);
}

/* The other device let go before a slow player answered the pause: the
 * player is not left paused */
static void test_handoff_resumed_during_pause(void)
{
    FakePlayer *slow = fake_player_new("slowhandoff", "Playing");
    MediaControl *mc = media_control_new();
    run_for(50);  /* Its status is asked for at the start */
    slow->delay_ms = 150;

    media_control_pause_for_handoff(mc);
    run_for(200);  /* Status read, pause sent but not answered yet */
    media_control_resume_handoff(mc);
    run_for(600);

    g_assert_cmpint(pauses(slow), ==, 1);
    g_assert_cmpint(plays(slow), ==, 1);
    g_autofree char *status = get_status(slow);
    g_assert_cmpstr(status, ==, "Playing");

    media_control_free(mc);
    fake_player_free(slow);
}

/* Another instance of the same app took the player's name while paused:
 * it was not paused here, it must not start playing */
static void test_resume_goes_to_the_paused_owner(void)
{
    FakePlayer *first = fake_player_new("same", "Playing");
    MediaControl *mc = media_control_new();

    ears(mc, true, true);
    ears(mc, false, true);
    g_assert_cmpint(pauses(first), ==, 1);

    fake_player_stop(first);
    FakePlayer *second = fake_player_new("same", "Paused");
    ears(mc, true, true);
    run_for(100);
    g_assert_cmpint(plays(second), ==, 0);
    g_assert_cmpint(plays(first), ==, 0);

    media_control_free(mc);
    fake_player_free(second);
    fake_player_free(first);
}

/* Freed with calls in flight: their answers must not reach it */
static void test_free_with_pending_calls(void)
{
    FakePlayer *slow = fake_player_new_delayed("pending", "Playing", 100);
    MediaControl *mc = media_control_new();

    media_control_on_ear_detection_changed(mc, true, true);
    media_control_on_ear_detection_changed(mc, false, true);
    media_control_free(mc);
    run_for(400);

    fake_player_free(slow);
}

/* Fell asleep: paused and rewound, and not resumed with the ears */
static void test_pause_for_sleep(void)
{
    FakePlayer *player = fake_player_new("asleep", "Playing");
    MediaControl *mc = media_control_new();

    ears(mc, true, true);
    media_control_pause_for_sleep(mc, 30);
    run_for(100);
    WAIT_FOR(pauses(player) >= 1);
    g_assert_cmpint(pauses(player), ==, 1);
    g_mutex_lock(&player->lock);
    g_assert_cmpint(player->seek_offset, ==, -30 * G_USEC_PER_SEC);
    g_mutex_unlock(&player->lock);

    ears(mc, true, false);
    ears(mc, true, true);
    g_assert_cmpint(plays(player), ==, 0);

    media_control_free(mc);
    fake_player_free(player);
}

int main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    test_bus = g_test_dbus_new(G_TEST_DBUS_NONE);
    g_test_dbus_up(test_bus);

    g_test_add_func("/media/one-out", test_one_out);
    g_test_add_func("/media/resumes-only-what-it-paused", test_resumes_only_what_it_paused);
    g_test_add_func("/media/both-out", test_both_out);
    g_test_add_func("/media/disabled", test_disabled);
    g_test_add_func("/media/first-state-is-not-a-change", test_first_state_is_not_a_change);
    g_test_add_func("/media/session-ended", test_session_ended);
    g_test_add_func("/media/pause-after-manual-resume", test_pause_after_manual_resume);
    g_test_add_func("/media/playback-started", test_playback_started);
    g_test_add_func("/media/playing-again-is-not-a-start", test_playing_again_is_not_a_start);
    g_test_add_func("/media/is-playing", test_is_playing);
    g_test_add_func("/media/skip", test_skip);
    g_test_add_func("/media/skip-latest-started", test_skip_latest_started);
    g_test_add_func("/media/skip-player-from-before", test_skip_player_from_before);
    g_test_add_func("/media/frozen-player", test_frozen_player);
    g_test_add_func("/media/back-in-during-pause", test_back_in_during_pause);
    g_test_add_func("/media/handoff", test_handoff);
    g_test_add_func("/media/handoff-resumed-during-pause", test_handoff_resumed_during_pause);
    g_test_add_func("/media/free-with-pending-calls", test_free_with_pending_calls);
    g_test_add_func("/media/pause-for-sleep", test_pause_for_sleep);
    g_test_add_func("/media/resume-goes-to-the-paused-owner", test_resume_goes_to_the_paused_owner);

    int result = g_test_run();

    g_test_dbus_down(test_bus);
    g_object_unref(test_bus);
    return result;
}
