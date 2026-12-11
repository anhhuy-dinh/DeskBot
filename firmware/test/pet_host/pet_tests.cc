// Minimal self-contained test runner (no external framework).
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <algorithm>
#include <string>
#include <vector>

#include "expressions.h"
#include "mood.h"
#include "wifi_args.h"
#include "honeycomb.h"
#include "time_zones.h"
#include "sfx.h"
#include "alarm.h"
#include "timer_clock.h"
#include "pomodoro.h"
#include "motion_detector.h"
#include "themes.h"
#include "tictactoe.h"
#include "touch_gesture.h"
#include "voice_endpoint.h"
#include "ribbon.h"
#include "theme_code.h"
#include "accessories.h"
#include "tts_stream.h"
#include "talk_motion.h"

#include <cstring>

#include "muse_pairing_vectors.h"
extern "C" {
#include "pairing_transcript.h"  // verbatim Muse C header, no C++ guards
}

using namespace pet;

static int g_failures = 0;
#define CHECK(cond)                                                       \
    do {                                                                  \
        if (!(cond)) {                                                    \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);   \
            ++g_failures;                                                 \
        }                                                                 \
    } while (0)

// The bot must never lose, whatever the player does (exhaustive over all player moves).
static void ExploreAll(TicTacToe g, std::mt19937& rng, int& games, int& bot_losses) {
    if (g.Over()) {
        ++games;
        if (g.Winner() == Cell::Player) ++bot_losses;
        return;
    }
    for (int i = 0; i < 9; ++i) {
        TicTacToe next = g;
        if (!next.Play(i, Cell::Player)) continue;
        if (!next.Over()) next.Play(next.BestBotMove(std::uniform_real_distribution<float>(0, 1)(rng)), Cell::Bot);
        ExploreAll(next, rng, games, bot_losses);
    }
}

static void TestTicTacToeUnbeatable() {
    std::mt19937 rng(42);
    int games = 0, losses = 0;
    ExploreAll(TicTacToe{}, rng, games, losses);  // player moves first
    TicTacToe bot_first;
    bot_first.Play(bot_first.BestBotMove(0.3f), Cell::Bot);
    ExploreAll(bot_first, rng, games, losses);
    CHECK(games > 100);
    CHECK(losses == 0);
    TicTacToe t;  // bot takes an immediate win
    t.Play(0, Cell::Bot); t.Play(1, Cell::Bot); t.Play(3, Cell::Player); t.Play(4, Cell::Player);
    CHECK(t.BestBotMove(0.0f) == 2);
}

static void TestExpressionNames() {
    CHECK(ExpressionFromName("happy") == Expression::Happy);
    CHECK(ExpressionFromName("crying") == Expression::Cry);
    CHECK(ExpressionFromName("loving") == Expression::HeartEyes);
    CHECK(ExpressionFromName("nonsense") == Expression::Neutral);
    for (int i = 0; i < (int)Expression::kCount; ++i) {
        auto e = static_cast<Expression>(i);
        CHECK(ExpressionFromName(ExpressionName(e)) == e);
    }
    uint32_t c = 0;
    CHECK(ParseHexColor("#35E6FF", c) && c == 0x35E6FF);
    CHECK(!ParseHexColor("#XYZ", c));
}

static void TestTouchGestures() {
    TouchGestureTracker t;
    t.Press(200, 200, 0);
    CHECK(t.Release(203, 201, 120) == TouchGesture::Tap);

    t.Press(233, 40, 0);
    t.Move(233, 120, 100);
    t.Move(235, 220, 200);
    CHECK(t.Release(236, 260, 260) == TouchGesture::SwipeDown);

    t.Press(150, 230, 0);  // stroke back and forth = petting
    uint32_t now = 0;
    for (int k = 0; k < 3; ++k) {
        for (int x = 150; x <= 310; x += 20) t.Move(x, 230, now += 20);
        for (int x = 310; x >= 150; x -= 20) t.Move(x, 230, now += 20);
    }
    CHECK(t.Release(150, 230, now) == TouchGesture::Pet);

    t.Press(233, 233, 0);
    CHECK(t.Poll(300) == TouchGesture::None);
    CHECK(t.Poll(800) == TouchGesture::LongPress);
    CHECK(t.Poll(900) == TouchGesture::None);
    CHECK(t.Release(233, 233, 1200) == TouchGesture::None);

    // Holding on after the long press does nothing more (settings are in the apps now).
    t.Press(233, 233, 0);
    CHECK(t.Poll(800) == TouchGesture::LongPress);
    CHECK(t.Poll(6000) == TouchGesture::None);
    CHECK(t.Release(233, 233, 6100) == TouchGesture::None);

    // Finger moving right-to-left is a left swipe.
    t.Press(380, 233, 0);
    t.Move(300, 233, 80);
    t.Move(150, 233, 160);
    CHECK(t.Release(90, 233, 220) == TouchGesture::SwipeLeft);
}

static ImuSample Rest() { return ImuSample{0, 0, 1.0f, 0, 0, 0}; }

static MotionEvent Feed(MotionDetector& d, const ImuSample& s, uint32_t& now, int samples,
                        MotionEvent want = MotionEvent::None) {
    MotionEvent seen = MotionEvent::None;
    for (int i = 0; i < samples; ++i) {
        now += 20;
        MotionEvent e = d.Update(s, now);
        if (e != MotionEvent::None && (want == MotionEvent::None || e == want)) seen = e;
    }
    return seen;
}

static void TestMotionDetector() {
    {  // shake: alternating large accelerations
        MotionDetector d;
        uint32_t now = 0;
        Feed(d, Rest(), now, 50);
        MotionEvent got = MotionEvent::None;
        for (int i = 0; i < 20 && got != MotionEvent::Shake; ++i) {
            float x = (i % 2) ? 2.0f : -2.0f;
            now += 20;
            MotionEvent e = d.Update(ImuSample{x, 0, 1.0f, 50, 0, 0}, now);
            if (e == MotionEvent::Shake) got = e;
        }
        CHECK(got == MotionEvent::Shake);
    }
    {  // knock: a single spike out of calm
        MotionDetector d;
        uint32_t now = 0;
        Feed(d, Rest(), now, 50);
        now += 20;
        d.Update(ImuSample{0, 0, 1.8f, 5, 0, 0}, now);
        CHECK(Feed(d, Rest(), now, 20, MotionEvent::Knock) == MotionEvent::Knock);
    }
    {  // pickup: sustained rotation, then put down after quiet
        MotionDetector d;
        uint32_t now = 0;
        Feed(d, Rest(), now, 50);
        CHECK(Feed(d, ImuSample{0.1f, 0.05f, 1.0f, 60, 20, 0}, now, 20, MotionEvent::PickedUp) ==
              MotionEvent::PickedUp);
        CHECK(Feed(d, Rest(), now, 120, MotionEvent::PutDown) == MotionEvent::PutDown);
    }
    {  // upside down and back
        MotionDetector d;
        uint32_t now = 0;
        Feed(d, Rest(), now, 50);
        CHECK(Feed(d, ImuSample{0, 0, -1.0f, 0, 0, 0}, now, 150, MotionEvent::UpsideDown) ==
              MotionEvent::UpsideDown);
        CHECK(Feed(d, Rest(), now, 150, MotionEvent::Upright) == MotionEvent::Upright);
    }
    {  // zero samples before the sensor is ready are ignored (no fake free fall)
        MotionDetector d;
        uint32_t now = 0;
        CHECK(Feed(d, ImuSample{0, 0, 0, 0, 0, 0}, now, 10) == MotionEvent::None);
        CHECK(Feed(d, Rest(), now, 50) == MotionEvent::None);
    }
    {  // resting does not produce events
        MotionDetector d;
        uint32_t now = 0;
        CHECK(Feed(d, Rest(), now, 500) == MotionEvent::None);
    }
}

static void TestMood() {
    MoodConfig cfg;
    Mood m(cfg);
    uint32_t now = 1000;
    m.OnStimulus(Stimulus::Tap, now);
    CHECK(m.BaseExpression(now + 1000) == Expression::Neutral);
    CHECK(m.BaseExpression(now + cfg.bored_ms) == Expression::Bored);
    CHECK(m.BaseExpression(now + cfg.sleepy_ms) == Expression::Sleepy);
    CHECK(m.BaseExpression(now + cfg.sleep_ms) == Expression::Asleep);
    // Waking from sleep with a tap gives a surprised reaction and resets idleness.
    Reaction r = m.OnStimulus(Stimulus::Tap, now + cfg.sleep_ms + 10);
    CHECK(r.valid && r.expr == Expression::Surprised);
    CHECK(!m.Asleep(now + cfg.sleep_ms + 20));
    // Lots of petting makes it happy and loving.
    for (int i = 0; i < 4; ++i) r = m.OnStimulus(Stimulus::Pet, now + 200000 + i);
    CHECK(r.expr == Expression::Love || r.expr == Expression::HeartEyes || r.expr == Expression::Shy);
    CHECK(m.BaseExpression(now + 200010) == Expression::Happy);
    // Shaking spins the eyes into a vortex; the third shake within 20 s makes it angry.
    CHECK(m.OnStimulus(Stimulus::Shake, 300000).expr == Expression::Vortex);
    m.OnStimulus(Stimulus::Shake, 301000);
    CHECK(m.OnStimulus(Stimulus::Shake, 302000).expr == Expression::Angry);
    // Upside down keeps it scared until upright.
    m.OnStimulus(Stimulus::UpsideDown, 400000);
    CHECK(m.BaseExpression(400500) == Expression::Scared);
    m.OnStimulus(Stimulus::Upright, 401000);
    CHECK(m.BaseExpression(401500) != Expression::Scared);
}

static void TestNap() {
    // With a nap length the pet wakes by itself and the idle cycle starts over.
    MoodConfig cfg;
    cfg.nap_ms = 5 * 60 * 1000;
    Mood m(cfg);
    uint32_t t0 = 1000;
    m.OnStimulus(Stimulus::Tap, t0);
    CHECK(m.Asleep(t0 + cfg.sleep_ms));
    CHECK(m.Asleep(t0 + cfg.sleep_ms + cfg.nap_ms - 1));
    uint32_t woke = t0 + cfg.sleep_ms + cfg.nap_ms;
    CHECK(!m.Asleep(woke));
    CHECK(m.BaseExpression(woke) != Expression::Asleep);
    CHECK(m.BaseExpression(woke + cfg.bored_ms) == Expression::Bored);
    CHECK(m.BaseExpression(woke + cfg.sleepy_ms) == Expression::Sleepy);
    CHECK(m.Asleep(woke + cfg.sleep_ms));                    // falls asleep again
    CHECK(!m.Asleep(woke + cfg.sleep_ms + cfg.nap_ms));      // and wakes again
    // A tap while napping still wakes it with a surprise.
    Reaction r = m.OnStimulus(Stimulus::Tap, woke + cfg.sleep_ms + 10);
    CHECK(r.valid && r.expr == Expression::Surprised);
    // Without a nap length (0) it sleeps until touched, as before.
    MoodConfig forever;
    forever.nap_ms = 0;
    Mood f(forever);
    f.OnStimulus(Stimulus::Tap, t0);
    CHECK(f.Asleep(t0 + forever.sleep_ms + 10u * 60 * 60 * 1000));

    // At night naps are off: it sleeps until touched, and wakes by itself again in the day.
    Mood n(cfg);
    n.OnStimulus(Stimulus::Tap, t0);
    n.SetNapsAllowed(false);
    CHECK(n.Asleep(woke));
    CHECK(n.Asleep(woke + 3u * 60 * 60 * 1000));
    n.SetNapsAllowed(true);
    CHECK(!n.Asleep(woke));

    // Night hours, wrapping past midnight, and an empty window when start == end.
    CHECK(IsNightHour(23, 22, 7) && IsNightHour(0, 22, 7) && IsNightHour(6, 22, 7));
    CHECK(!IsNightHour(7, 22, 7) && !IsNightHour(12, 22, 7) && !IsNightHour(21, 22, 7));
    CHECK(IsNightHour(2, 1, 5) && !IsNightHour(5, 1, 5) && !IsNightHour(0, 1, 5));
    CHECK(!IsNightHour(3, 0, 0));
}

static void TestTimeZones() {
    CHECK(TimeZoneLabel(0) == "UTC");
    CHECK(TimeZoneLabel(420) == "UTC+7");
    CHECK(TimeZoneLabel(-210) == "UTC-3:30");
    CHECK(TimeZoneLabel(345) == "UTC+5:45");
    // Sorted west to east, every offset distinct, and each one finds itself.
    for (int i = 0; i < TimeZoneCount(); ++i) {
        if (i > 0) CHECK(TimeZoneOffset(i) > TimeZoneOffset(i - 1));
        CHECK(NearestTimeZone(TimeZoneOffset(i)) == i);
        CHECK(TimeZoneCity(i)[0] != 0);
    }
    CHECK(TimeZoneOffset(NearestTimeZone(0)) == 0);
    CHECK(TimeZoneOffset(NearestTimeZone(425)) == 420);  // odd values snap to the nearest
    CHECK(TimeZoneOffset(NearestTimeZone(-2000)) == -720);
    CHECK(TimeZoneOffset(NearestTimeZone(2000)) == 840);
}

static void TestHoneycomb() {
    CHECK(HoneycombLayout(0, 120, 104, 0).empty());
    // 8 apps: 3-2-3, the middle row sits in the gaps; 7 themes: 2-3-2.
    auto a = HoneycombLayout(8, 120, 104, 0);
    CHECK(a.size() == 8);
    CHECK(a[0].y < 0 && a[0].y == a[2].y && a[3].y == 0 && a[5].y == -a[0].y);
    CHECK(a[0].x == -120 && a[1].x == 0 && a[3].x == -60 && a[4].x == 60);
    auto t = HoneycombLayout(7, 120, 104, 0);
    CHECK(t.size() == 7 && t[0].x == -60 && t[2].x == -120 && t[3].y == 0 && t[6].x == 60);
    // On a 466 px round screen every icon stays inside the circle, edge icons a bit smaller.
    for (int n = 1; n <= 8; ++n) {
        for (const auto& s : HoneycombLayout(n, 120, 104, 225)) {
            CHECK(std::hypot(s.x, s.y) + s.d / 2.0 <= 225.5);
            CHECK(s.d >= 62 && s.d <= 104);
        }
    }
    CHECK(HoneycombLayout(1, 120, 104, 225)[0].d == 104);
    CHECK(HoneycombHeight(8, 120, 104) == 2 * 104 + 104);
}

static void TestWifiArgs() {
    std::string ssid, pass;
    CHECK(ParseWifiArgs("Home secret123", &ssid, &pass) && ssid == "Home" && pass == "secret123");
    CHECK(ParseWifiArgs("My Home secret123", &ssid, &pass) && ssid == "My Home" && pass == "secret123");
    CHECK(ParseWifiArgs("\"My Home\" pass word 1", &ssid, &pass) && ssid == "My Home" && pass == "pass word 1");
    CHECK(ParseWifiArgs("\"Cafe\"", &ssid, &pass) && ssid == "Cafe" && pass.empty());  // open network
    CHECK(ParseWifiArgs("\"Say \\\"hi\\\"\" x", &ssid, &pass) && ssid == "Say \"hi\"" && pass == "x");
    CHECK(!ParseWifiArgs("", &ssid, &pass));
    CHECK(!ParseWifiArgs("\"unterminated pass", &ssid, &pass));
    CHECK(!ParseWifiArgs(std::string("\"") + std::string(33, 'a') + "\" p", &ssid, &pass));  // SSID > 32 bytes
    CHECK(!ParseWifiArgs("\"ok\" " + std::string(65, 'p'), &ssid, &pass));                // password > 64 bytes
}

static void TestSfx() {
    // Every sound renders, stays inside 16-bit range without hard clipping, and is short.
    for (int i = 1; i <= static_cast<int>(Sound::Alarm); ++i) {
        auto pcm = SynthesizeSfx(static_cast<Sound>(i), 24000, 7);
        CHECK(!pcm.empty());
        CHECK(pcm.size() < 24000 * 2);  // under 2 s
        int peak = 0;
        for (int16_t v : pcm) peak = std::max(peak, std::abs(static_cast<int>(v)));
        CHECK(peak > 1000 && peak < 32767);
    }
    CHECK(SynthesizeSfx(Sound::None, 24000).empty());
}

static void TestFaces() {
    // New expressions carry their special visuals.
    CHECK(FaceFor(Expression::Vortex).glyph == Glyph::Spiral);
    CHECK(FaceFor(Expression::Cry).tears);
    CHECK(FaceFor(Expression::Yawn).mouth.open > 0.9f);
    MouthShape a = FaceFor(Expression::Sad).mouth, b = FaceFor(Expression::Happy).mouth;
    MouthShape mid = Lerp(a, b, 0.5f);
    CHECK(mid.curve > a.curve && mid.curve < b.curve);
}

static void TestAlarm() {
    DailyAlarm a;
    CHECK(!a.Check(1, 7, 0));  // off by default
    a.Set(true, 7, 30);
    CHECK(!a.Check(1, 7, 29));
    CHECK(a.Check(1, 7, 30));   // rings at the minute
    CHECK(!a.Check(1, 7, 30));  // once per day, not every second of that minute
    CHECK(!a.Check(1, 7, 31));
    CHECK(a.Check(2, 7, 30));   // again the next day
    a.Set(false, 7, 30);
    CHECK(!a.Check(3, 7, 30));
}

static void TestTimerClock() {
    TimerClock t;
    // Nothing set: Start runs a stopwatch that counts up and pauses.
    t.Start(1000);
    CHECK(!t.countdown());
    CHECK(t.ShownMs(4000) == 3000);
    t.Pause(4000);
    CHECK(t.ShownMs(9000) == 3000);
    t.Start(10000);
    CHECK(t.ShownMs(11000) == 4000);
    t.Reset();
    CHECK(t.ShownMs(12000) == 0 && !t.running());

    // Minutes added: a countdown that finishes exactly once.
    t.AddMs(60000, 0);
    CHECK(t.countdown() && t.ShownMs(0) == 60000);
    t.Start(0);
    CHECK(t.ShownMs(15000) == 45000);
    CHECK(!t.CheckFinished(59999));
    CHECK(t.CheckFinished(60000));
    CHECK(!t.running() && t.ShownMs(61000) == 0);
    CHECK(!t.CheckFinished(70000));

    // Adding time while running is ignored (stop first).
    t.Reset();
    t.Start(0);
    t.AddMs(60000, 500);
    CHECK(!t.countdown());
}

static void TestPomodoro() {
    Pomodoro p;
    p.SetPreset(30, 10);
    CHECK(!p.running() && p.phase() == Pomodoro::Phase::Focus && p.round() == 1);
    CHECK(p.RemainingMs(0) == 30u * 60000);
    p.Start(0);
    CHECK(!p.Update(29u * 60000));
    CHECK(p.RemainingMs(29u * 60000) == 60000);
    // Focus ends: break starts, the change is reported once.
    CHECK(p.Update(30u * 60000));
    CHECK(p.phase() == Pomodoro::Phase::Break && p.RemainingMs(30u * 60000) == 10u * 60000);
    CHECK(!p.Update(30u * 60000 + 1000));
    // Pausing freezes the clock.
    p.Pause(35u * 60000);
    CHECK(p.RemainingMs(50u * 60000) == 5u * 60000);
    p.Start(50u * 60000);
    // Break ends: next focus round.
    CHECK(p.Update(55u * 60000));
    CHECK(p.phase() == Pomodoro::Phase::Focus && p.round() == 2);
    // Presets only change while stopped, and reset the cycle.
    p.SetPreset(50, 10);
    CHECK(p.focus_min() == 30);
    p.Reset();
    p.SetPreset(50, 10);
    CHECK(p.focus_min() == 50 && p.round() == 1 && p.RemainingMs(0) == 50u * 60000);
}

// The Muse Link setup v5 transcript (signed and bound into the session keys) must
// match the SDK's published vectors byte for byte, or the app rejects the pairing.
static void TestMusePairingVectors() {
    for (const auto& v : kMusePairingVectors) {
        pairing_transcript_fields_t f = {};
        f.device_id = v.device_id;
        f.node_id = v.node_id;
        f.mac = v.mac;
        f.firmware_version = v.firmware_version;
        f.mobile_pub = v.mobile_pub;
        f.device_pub = v.device_pub;
        f.mobile_nonce = v.mobile_nonce;
        f.device_nonce = v.device_nonce;
        char* t = pairing_transcript_build(v.community, v.epoch, v.policy, &f);
        CHECK(t != nullptr);
        if (t) {
            if (std::strcmp(t, v.transcript) != 0) std::printf("  vector %s: transcript differs\n", v.name);
            CHECK(std::strcmp(t, v.transcript) == 0);
            std::free(t);
        }
        // An official (non-community) pairing needs a positive epoch; a community one 0.
        CHECK(pairing_transcript_build(v.community, v.community ? 1 : 0, v.policy, &f) == nullptr);
        CHECK(pairing_transcript_build(v.community, v.epoch, "unknown_policy", &f) == nullptr);
    }
    CHECK(sizeof(kMusePairingVectors) / sizeof(kMusePairingVectors[0]) == 5);
}

// The pink theme wears the ribbon, and the bow stays inside its box at any tilt the
// renderer uses (it sways a little).
static void TestRibbon() {
    int pink = BuiltinThemeIndex("pink");
    CHECK(pink >= 0);
    CHECK(pink >= 0 && BuiltinTheme(pink).Has(kAccBow));
    CHECK(!BuiltinTheme(0).Has(kAccBow));
    for (float tilt : {-25.0f, -12.0f, 0.0f, 12.0f, 25.0f}) {
        RibbonShape r = MakeRibbon(150, 100, tilt);
        for (const auto& p : r.parts) {
            if (p.circle) {
                CHECK(p.r > 1);
                CHECK(p.p[0].x - p.r >= 0 && p.p[0].x + p.r <= 150);
                CHECK(p.p[0].y - p.r >= 0 && p.p[0].y + p.r <= 100);
            } else {
                for (const auto& q : p.p) CHECK(q.x >= 0 && q.x <= 150 && q.y >= 0 && q.y <= 100);
            }
        }
    }
    // Untilted, the bow is mirror-symmetric about the box's centre line.
    RibbonShape r = MakeRibbon(150, 100, 0);
    float sum = 0;
    for (const auto& p : r.parts) sum += p.circle ? p.p[0].x - 75 : (p.p[0].x + p.p[1].x + p.p[2].x) / 3 - 75;
    CHECK(sum > -1 && sum < 1);
}

// Theme codes: what a parsed code means, shared with site/theme_code.js (keep the
// vectors in step with it).
static void TestThemeCodeVectors() {
    EyeTheme t;
    // 1. Canonical: formats back to itself.
    const char* full = "v1;n=ocean;e=2EC4FF;a=FF70A6;b=000000;s=105;w=90;h=120;r=80;sp=110;g=0;sh=1;m=cat;mt=12;mw=80;x=bow+glasses";
    CHECK(ParseThemeCode(full, &t));
    CHECK(t.name == "ocean" && t.eye == 0x2EC4FF && t.accent == 0xFF70A6 && t.bg == 0);
    CHECK(std::fabs(t.size - 1.05f) < 1e-4f && std::fabs(t.eye_w - 0.9f) < 1e-4f && std::fabs(t.eye_h - 1.2f) < 1e-4f);
    CHECK(std::fabs(t.roundness - 0.8f) < 1e-4f && t.spacing == 110 && !t.glint && t.shading);
    CHECK(t.mouth == MouthStyle::Cat && t.mouth_thickness == 12 && std::fabs(t.mouth_width - 0.8f) < 1e-4f);
    CHECK(t.accessories == (kAccBow | kAccGlasses));
    CHECK(FormatThemeCode(t) == full);
    // 2. Minimal: everything else keeps the defaults (today's look).
    CHECK(ParseThemeCode("v1;n=Plain Jane", &t));
    CHECK(FormatThemeCode(t) == "v1;n=Plain Jane;e=35E6FF;a=FF5FA2;b=000000;s=100;w=100;h=100;r=100;sp=98;g=1;sh=1;m=line;mt=10;mw=100;x=");
    // 3. Out of range, unknown keys/accessories, odd order: clamped and ignored.
    CHECK(ParseThemeCode("v1;x=crown+jetpack+cat_ears;s=500;w=10;sp=999;mt=1;zz=9;m=wobbly;n=x_1-2;", &t));
    CHECK(FormatThemeCode(t) == "v1;n=x_1-2;e=35E6FF;a=FF5FA2;b=000000;s=130;w=70;h=100;r=100;sp=130;g=1;sh=1;m=line;mt=5;mw=100;x=cat_ears+crown");
}

static void TestThemeCode() {
    TestThemeCodeVectors();
    EyeTheme t;
    t.name = "keep";
    // Rejected: no version / another version first, no name, bad names, colours, numbers.
    for (const char* bad : {"", "n=a;v1", "v2;n=a", "v1", "v1;n=", "v1;n=a=b", "v1;n=12345678901234567",
                            "v1;n=a/b", "v1;n=   ", "v1;n= a", "v1;n=a ", "v1;n=a;e=12345", "v1;n=a;e=GGGGGG", "v1;n=a;e=#123456", "v1;n=a;s=1.5",
                            "v1;n=a;s=", "v1;n=a;g=2", "v1;n=a;sh=yes"}) {
        EyeTheme u = t;
        CHECK(!ParseThemeCode(bad, &u));
        CHECK(u.name == "keep");  // untouched on failure
    }
    CHECK(!ParseThemeCode(std::string("v1;n=a;") + std::string(200, ';'), &t));
    // Every built-in theme, and the longest possible code, round-trip within the limit.
    for (int i = 0; i < BuiltinThemeCount(); ++i) {
        EyeTheme u;
        std::string code = FormatThemeCode(BuiltinTheme(i));
        CHECK(ParseThemeCode(code, &u));
        CHECK(FormatThemeCode(u) == code);
        CHECK(u.name == BuiltinTheme(i).name && u.accessories == BuiltinTheme(i).accessories);
    }
    EyeTheme big;
    big.name = "Sixteen chars ok";
    big.mouth = MouthStyle::None;
    big.accessories = (1u << kAccessoryCount) - 1;
    std::string code = FormatThemeCode(big);
    CHECK(code.size() <= kMaxThemeCodeLen);
    EyeTheme back;
    CHECK(ParseThemeCode(code, &back) && back.accessories == big.accessories && back.mouth == MouthStyle::None);
}

// Accessories: few parts each; head accessories stay on the round screen for every eye
// size, shape and spacing a theme code allows, as the face moves about.
static void TestAccessories() {
    int checked = 0;
    for (float s : {0.6f, 0.8f, 1.0f, 1.3f})
        for (float w : {0.7f, 1.0f, 1.3f})
            for (float h : {0.7f, 1.0f, 1.3f})
                for (int sp : {70, 98, 130}) {
                    FaceAnchors f;
                    f.size = s;
                    f.cy = 233 - 24 * s;  // the renderer lifts the eyes for the mouth
                    EyeTheme t;
                    t.size = s;
                    t.eye_w = w;
                    t.spacing = sp;
                    f.spacing = EyeSpacingPx(t, 466);
                    // The eyes stay apart and on the screen.
                    CHECK(f.spacing - 118 * s * w / 2 >= 0);
                    CHECK(f.spacing + 118 * s * w / 2 <= 233 - 20 + 0.01f);
                    if (sp == 98 && s == 1.0f && w == 1.0f) CHECK(std::fabs(f.spacing - 98) < 0.01f);
                    f.eye_w = 118 * s * w;
                    f.eye_h = 150 * s * h;
                    for (int b = 0; b < kAccessoryCount; ++b) {
                        Accessory a = static_cast<Accessory>(1u << b);
                        AccessoryParts p = MakeAccessory(a, f);
                        if (p.count == 0) std::printf("  empty %s s=%.1f w=%.1f h=%.1f sp=%d\n", AccessoryName(b), s, w, h, sp);
                        CHECK(p.count > 0 && p.count <= AccessoryParts::kMax);
                        if (AccessoryOnFace(a)) continue;
                        for (int i = 0; i < p.count; ++i) {
                            const AccPart& q = p.parts[i];
                            // The part's outline points (circles: the edge), each with its
                            // stroke, at the farthest the face moves.
                            std::vector<std::pair<AccPoint, float>> pts;
                            if (q.kind == AccKind::Tri) for (auto v : q.p) pts.push_back({v, 0.0f});
                            if (q.kind == AccKind::Circle) pts.push_back({q.p[0], q.r});
                            if (q.kind == AccKind::Rect || q.kind == AccKind::Ring)
                                for (float x : {q.p[0].x, q.p[1].x})
                                    for (float y : {q.p[0].y, q.p[1].y}) pts.push_back({{x, y}, q.w / 2});
                            if (q.kind == AccKind::Line) pts = {{q.p[0], q.w / 2}, {q.p[1], q.w / 2}};
                            for (auto [pt, pad] : pts) {
                                float dx = std::fabs(pt.x - 233) + f.move_x, dy = std::fabs(pt.y - 233) + f.move_y;
                                bool in = std::hypot(dx, dy) + pad <= 233;
                                if (!in) std::printf("  acc %s s=%.1f w=%.1f h=%.1f sp=%d part %d\n", AccessoryName(b), s, w, h, sp, i);
                                CHECK(in);
                            }
                        }
                        ++checked;
                    }
                }
    CHECK(checked > 0);
    // At the default face, a hat is drawn at full size (not shrunk to nothing).
    AccessoryParts hat = MakeAccessory(kAccHat, FaceAnchors{});
    float x1, y1, x2, y2;
    AccessoryBounds(hat.parts.data(), hat.count, &x1, &y1, &x2, &y2);
    CHECK(y2 - y1 > 70);
}

// Two quick taps in the same spot: the first still reports Tap at once (no delay for
// single taps), the second reports DoubleTap instead of Tap.
static void TestDoubleTap() {
    TouchGestureTracker t;
    t.Press(200, 200, 1000);
    CHECK(t.Release(202, 201, 1080) == TouchGesture::Tap);
    t.Press(205, 198, 1300);
    CHECK(t.Release(205, 199, 1370) == TouchGesture::DoubleTap);
    // A third tap right after starts over: a plain Tap, not another DoubleTap.
    t.Press(204, 200, 1500);
    CHECK(t.Release(204, 200, 1560) == TouchGesture::Tap);

    // Too slow between the taps: two single taps.
    t.Press(200, 200, 5000);
    CHECK(t.Release(200, 200, 5080) == TouchGesture::Tap);
    t.Press(200, 200, 5500);
    CHECK(t.Release(200, 200, 5560) == TouchGesture::Tap);

    // Too far apart: two single taps.
    t.Press(100, 200, 8000);
    CHECK(t.Release(100, 200, 8060) == TouchGesture::Tap);
    t.Press(220, 200, 8200);
    CHECK(t.Release(220, 200, 8260) == TouchGesture::Tap);

    // A swipe right after a tap is still a swipe, and resets the pairing.
    t.Press(200, 233, 10000);
    CHECK(t.Release(200, 233, 10060) == TouchGesture::Tap);
    t.Press(380, 233, 10200);
    t.Move(300, 233, 10260);
    t.Move(150, 233, 10320);
    CHECK(t.Release(90, 233, 10380) == TouchGesture::SwipeLeft);
    t.Press(200, 233, 10500);
    CHECK(t.Release(200, 233, 10560) == TouchGesture::Tap);

    // A long press between taps doesn't pair them.
    t.Press(233, 233, 20000);
    CHECK(t.Release(233, 233, 20050) == TouchGesture::Tap);
    t.Press(233, 233, 20200);
    CHECK(t.Poll(20950) == TouchGesture::LongPress);
    CHECK(t.Release(233, 233, 21000) == TouchGesture::None);
    t.Press(233, 233, 21100);
    CHECK(t.Release(233, 233, 21160) == TouchGesture::Tap);
}

// Synthetic 16 kHz audio for the endpoint tests: Gaussian noise of a given RMS, and a
// "voice" (a 180 Hz tone plus the noise).
struct Mic {
    std::mt19937 rng{7};
    double phase = 0;
    void Noise(int16_t* out, int n, float rms) {
        std::normal_distribution<float> d(0.0f, rms);
        for (int i = 0; i < n; ++i) out[i] = static_cast<int16_t>(std::fmax(-32767.f, std::fmin(32767.f, d(rng))));
    }
    void Voice(int16_t* out, int n, float amp, float noise_rms) {
        Noise(out, n, noise_rms);
        for (int i = 0; i < n; ++i) {
            phase += 2 * 3.14159265358979 * 180.0 / 16000.0;
            out[i] = static_cast<int16_t>(std::fmax(-32767.0, std::fmin(32767.0, out[i] + amp * std::sin(phase))));
        }
    }
};

// Feeds 20 ms frames of noise (amp 0) or voice for `ms`; returns the first non-Continue
// result and the time (ms since the start of the endpoint) it came at.
static VoiceEndpointResult Run(VoiceEndpoint& ep, Mic& mic, uint32_t ms, float amp, float noise,
                               uint32_t& at_ms) {
    int16_t frame[320];
    for (uint32_t t = 0; t < ms; t += 20) {
        if (amp > 0) mic.Voice(frame, 320, amp, noise);
        else mic.Noise(frame, 320, noise);
        VoiceEndpointResult r = ep.Feed(frame, 320);
        if (r != VoiceEndpointResult::Continue) {
            at_ms = ep.elapsed_ms();
            return r;
        }
    }
    return VoiceEndpointResult::Continue;
}

static void TestVoiceEndpoint() {
    uint32_t at = 0;
    {  // 1 s of room noise, 2 s of speech, then quiet: ends 1.2 s after the speech.
        VoiceEndpoint ep;
        Mic mic;
        CHECK(Run(ep, mic, 1000, 0, 150, at) == VoiceEndpointResult::Continue);
        CHECK(!ep.speech_started());
        CHECK(Run(ep, mic, 2000, 5000, 150, at) == VoiceEndpointResult::Continue);
        CHECK(ep.speech_started());
        CHECK(Run(ep, mic, 3000, 0, 150, at) == VoiceEndpointResult::SpeechEnded);
        CHECK(at >= 4180 && at <= 4240);
        // The result latches.
        int16_t frame[320] = {};
        CHECK(ep.Feed(frame, 320) == VoiceEndpointResult::SpeechEnded);
    }
    {  // Pauses shorter than 1.2 s between words don't end the turn.
        VoiceEndpoint ep;
        Mic mic;
        Run(ep, mic, 500, 0, 150, at);
        for (int k = 0; k < 4; ++k) {
            CHECK(Run(ep, mic, 600, 4000, 150, at) == VoiceEndpointResult::Continue);
            CHECK(Run(ep, mic, 900, 0, 150, at) == VoiceEndpointResult::Continue);
        }
        CHECK(Run(ep, mic, 2000, 0, 150, at) == VoiceEndpointResult::SpeechEnded);
    }
    {  // Talking on and on: cut at the 20 s cap.
        VoiceEndpoint ep;
        Mic mic;
        VoiceEndpointResult r = VoiceEndpointResult::Continue;
        while (r == VoiceEndpointResult::Continue && ep.elapsed_ms() < 30000) {
            r = Run(ep, mic, 400, 5000, 150, at);
            if (r == VoiceEndpointResult::Continue) r = Run(ep, mic, 120, 0, 150, at);
        }
        CHECK(r == VoiceEndpointResult::MaxLength);
        CHECK(at == 20000);
    }
    {  // Nobody speaks: give up after no_speech_ms. A click (40 ms) isn't speech.
        VoiceEndpointConfig cfg;
        cfg.no_speech_ms = 5000;
        VoiceEndpoint ep(cfg);
        Mic mic;
        Run(ep, mic, 2000, 0, 150, at);
        CHECK(Run(ep, mic, 40, 8000, 150, at) == VoiceEndpointResult::Continue);
        CHECK(Run(ep, mic, 6000, 0, 150, at) == VoiceEndpointResult::NoSpeech);
        CHECK(at == 5000);
        CHECK(!ep.speech_started());
    }
    {  // Speech that starts late, but before the give-up, still counts.
        VoiceEndpointConfig cfg;
        cfg.no_speech_ms = 5000;
        VoiceEndpoint ep(cfg);
        Mic mic;
        Run(ep, mic, 4000, 0, 150, at);
        CHECK(Run(ep, mic, 1500, 5000, 150, at) == VoiceEndpointResult::Continue);
        CHECK(Run(ep, mic, 2000, 0, 150, at) == VoiceEndpointResult::SpeechEnded);
    }
    {  // The noise floor follows the room: down at once, up within seconds.
        VoiceEndpointConfig cfg;
        cfg.no_speech_ms = 60000;
        cfg.max_ms = 60000;
        cfg.silence_end_ms = 60000;  // the step up reads as speech for a while; keep going
        VoiceEndpoint ep(cfg);
        Mic mic;
        Run(ep, mic, 2000, 0, 150, at);
        CHECK(ep.noise_floor() > 90 && ep.noise_floor() < 170);
        Run(ep, mic, 10000, 0, 1200, at);
        CHECK(ep.noise_floor() > 800 && ep.noise_floor() < 1300);
        Run(ep, mic, 100, 0, 150, at);
        CHECK(ep.noise_floor() < 170);
    }
    {  // A steady loud room (fan, traffic) from the start isn't speech.
        VoiceEndpointConfig cfg;
        cfg.no_speech_ms = 5000;
        VoiceEndpoint ep(cfg);
        Mic mic;
        CHECK(Run(ep, mic, 6000, 0, 1200, at) == VoiceEndpointResult::NoSpeech);
        // ...and a voice over it is.
        VoiceEndpoint ep2(cfg);
        Run(ep2, mic, 1000, 0, 1200, at);
        CHECK(Run(ep2, mic, 1500, 9000, 1200, at) == VoiceEndpointResult::Continue);
        CHECK(ep2.speech_started());
        CHECK(Run(ep2, mic, 2000, 0, 1200, at) == VoiceEndpointResult::SpeechEnded);
    }
}

// ---- cloud TTS helpers (tts_stream) ----

static void CollectAudio(void* ctx, const uint8_t* bytes, size_t n) {
    static_cast<std::string*>(ctx)->append(reinterpret_cast<const char*>(bytes), n);
}

static void TestTtsStream() {
    uint8_t out[64];
    {  // base64, in place, with junk skipped and padding
        CHECK(Base64Decode("aGVsbG8=", 8, out) == 5 && memcmp(out, "hello", 5) == 0);
        CHECK(Base64Decode("aGVs\r\nbG8", 9, out) == 5 && memcmp(out, "hello", 5) == 0);
        CHECK(Base64Decode("AAEC\\/w==", 9, out) == 4 && out[3] == 0xff);  // JSON's escaped slash
        char inplace[] = "AAEC/w==";
        size_t n = Base64Decode(inplace, strlen(inplace), reinterpret_cast<uint8_t*>(inplace));
        CHECK(n == 4 && (uint8_t)inplace[0] == 0 && (uint8_t)inplace[1] == 1 && (uint8_t)inplace[2] == 2 &&
              (uint8_t)inplace[3] == 0xff);
    }
    {  // SSE: audio from data lines, split anywhere, CRLF, two parts in a line, other lines ignored
        const char* body =
            ": keepalive\r\n"
            "data: {\"candidates\":[{\"content\":{\"parts\":[{\"inlineData\":{\"mimeType\":\"audio/l16; rate=24000\","
            "\"data\": \"aGVs\"}}]}}]}\r\n\r\n"
            "data: {\"candidates\":[{\"content\":{\"parts\":[{\"inlineData\":{\"data\":\"bG8g\"}},"
            "{\"inlineData\":{\"data\":\"d29y\"}}]}}],\"usageMetadata\":{}}\n\n"
            "data: {\"candidates\":[{\"finishReason\":\"STOP\"}]}\n"
            "data: {\"candidates\":[{\"content\":{\"parts\":[{\"inlineData\":{\"data\":\"bGQ=\"}}]}}]}";
        for (size_t split : {size_t(1), size_t(7), size_t(64), strlen(body)}) {
            char line[256];
            SseAudioExtractor x(line, sizeof(line));
            std::string audio;
            for (size_t off = 0; off < strlen(body); off += split) {
                size_t n = std::min(split, strlen(body) - off);
                x.Feed(body + off, n, CollectAudio, &audio);
            }
            x.Finish(CollectAudio, &audio);
            CHECK(audio == "hello world");
            CHECK(x.parts() == 4);
            CHECK(x.lines() == 4);
            CHECK(!x.saw_error());
            CHECK(x.overflows() == 0);
        }
    }
    {  // a line too long for the buffer is skipped; the next one still works
        char line[40];
        SseAudioExtractor x(line, sizeof(line));
        std::string audio;
        std::string body = "data: {\"data\":\"" + std::string(60, 'A') + "\"}\ndata: {\"data\":\"aGk=\"}\n";
        x.Feed(body.data(), body.size(), CollectAudio, &audio);
        CHECK(audio == "hi");
        CHECK(x.overflows() == 1);
        const char* err = "data: {\"error\":{\"code\":500}}\n";
        x.Feed(err, strlen(err), CollectAudio, &audio);
        CHECK(x.saw_error());
    }
    {  // request body and text
        CHECK(CleanSpeechText("  **Hi** there!\n\n# Title\tok  ", 100) == "Hi there! Title ok");
        CHECK(CleanSpeechText("caf\xc3\xa9", 4) == "caf");  // never splits a character
        std::string body = BuildTtsRequest("He said \"hi\"\\", "", "Kore");
        CHECK(body ==
              "{\"contents\":[{\"parts\":[{\"text\":\"He said \\\"hi\\\"\\\\\"}]}],\"generationConfig\":"
              "{\"responseModalities\":[\"AUDIO\"],\"speechConfig\":{\"voiceConfig\":{\"prebuiltVoiceConfig\":"
              "{\"voiceName\":\"Kore\"}}}}}");
        CHECK(BuildTtsRequest("x", "Say warmly: ", "Puck").find("\"text\":\"Say warmly: x\"") != std::string::npos);
        std::string ctl;
        AppendJsonEscaped(ctl, std::string_view("\x01", 1));
        CHECK(ctl == "\\u0001");
    }
    {  // error bodies
        const char* e429 =
            "{\"error\":{\"code\":429,\"message\":\"You exceeded your current quota.\",\"status\":"
            "\"RESOURCE_EXHAUSTED\",\"details\":[{\"@type\":\"type.googleapis.com/google.rpc.RetryInfo\","
            "\"retryDelay\": \"37.2s\"}]}}";
        CHECK(ParseRetryDelayS(e429) == 38);
        CHECK(ParseRetryDelayS("{\"retryDelay\":\"5s\"}") == 5);
        CHECK(ParseRetryDelayS("{}") == -1);
        CHECK(ParseErrorMessage(e429, 100) == "You exceeded your current quota.");
        CHECK(ParseErrorMessage(e429, 3) == "You");
        CHECK(ParseErrorMessage("{\"message\":\"a \\\"b\\\"\"}", 100) == "a \"b\"");
        CHECK(ClassifyTtsStatus(200) == TtsOutcome::kOk);
        CHECK(ClassifyTtsStatus(429) == TtsOutcome::kRateLimited);
        CHECK(ClassifyTtsStatus(400) == TtsOutcome::kRejected);
        CHECK(ClassifyTtsStatus(403) == TtsOutcome::kRejected);
        CHECK(ClassifyTtsStatus(503) == TtsOutcome::kTransient);
        CHECK(ClassifyTtsStatus(0) == TtsOutcome::kTransient);
    }
    {  // model fallback: primary, the other once on 429, none while both cool down
        TtsModelPolicy p;
        CHECK(p.Pick(0) == 0);
        p.OnRateLimited(0, 1000, 30);
        CHECK(p.Pick(1000) == 1);
        CHECK(p.Pick(1000, 1u << 1) == -1);  // the fallback was tried for this reply
        p.OnRateLimited(1, 1000, -1);        // no hint: a minute
        CHECK(p.Pick(2000) == -1);
        CHECK(p.CooldownLeftMs(0, 2000) == 29000);
        CHECK(p.Pick(31000) == 0);
        CHECK(p.Pick(31000, 1u) == -1);
        CHECK(p.Pick(61000, 1u) == 1);
        p.Clear();
        CHECK(p.Pick(0) == 0);
    }
    {  // mouth: shut in silence and hiss, opens on speech, closes soon after it ends
        MouthEnvelope m;
        int16_t frame[720];
        auto fill = [&](int amp) {
            for (int i = 0; i < 720; ++i) frame[i] = static_cast<int16_t>(amp * std::sin(i * 0.3));
        };
        fill(0);
        CHECK(m.Feed(frame, 720) == 0.0f);
        fill(200);  // RMS ~141: below the gate
        CHECK(m.Feed(frame, 720) == 0.0f);
        fill(8000);
        float l = 0;
        for (int i = 0; i < 3; ++i) l = m.Feed(frame, 720);
        CHECK(l > 0.6f && l <= 1.0f);
        fill(2500);  // a quieter syllable still opens it some
        for (int i = 0; i < 3; ++i) l = m.Feed(frame, 720);
        CHECK(l > 0.15f && l < 0.9f);
        fill(0);
        int frames = 0;
        while (m.Feed(frame, 720) > 0 && frames < 50) ++frames;
        CHECK(frames > 0 && frames <= 8);  // closed within ~250 ms
    }
    {  // resampler: same rate copies; 24 -> 16 kHz keeps the length and the waveform
        LinearResampler r;
        r.Configure(24000, 24000);
        int16_t in[300], o[600];
        for (int i = 0; i < 300; ++i) in[i] = static_cast<int16_t>(i * 10);
        CHECK(r.Process(in, 300, o, 600) == 300 && o[299] == 2990);
        r.Configure(24000, 16000);
        size_t total = 0;
        for (int k = 0; k < 4; ++k) total += r.Process(in + k * 75, 75, o + total, 600 - total);
        CHECK(total == 200);
        bool ramp = true;
        for (size_t i = 0; i < total; ++i) ramp = ramp && std::abs(o[i] - static_cast<int>(i * 15)) <= 1;
        CHECK(ramp);
        r.Configure(16000, 48000);
        CHECK(r.Process(in, 100, o, 600) == 298);  // up to the last input sample
        CHECK(r.MaxOut(100) >= 298);
    }
}

// ---- smooth speech start, sentence split, talking face ----

static void TestPlayoutGate() {
    {  // waits for the prebuffer, then plays chunks
        PlayoutGate g(100, 50, 10);
        CHECK(g.Next(0, false) == 0);
        CHECK(g.Next(99, false) == 0 && !g.started());
        CHECK(g.Next(100, false) == 10 && g.started());
        CHECK(g.Next(90, false) == 10);
        CHECK(g.underruns() == 0);
    }
    {  // a short reply plays as soon as the stream ends, tail included
        PlayoutGate g(100, 50, 10);
        CHECK(g.Next(25, false) == 0);
        CHECK(g.Next(25, true) == 10);
        CHECK(g.Next(15, true) == 10);
        CHECK(g.Next(5, true) == 5);
        CHECK(g.Next(0, true) == 0);
        CHECK(g.underruns() == 0);
    }
    {  // an underrun mid-stream pauses until the rebuffer is in (or the end), counted once
        PlayoutGate g(100, 50, 10);
        CHECK(g.Next(100, false) == 10);
        CHECK(g.Next(9, false) == 0);
        CHECK(g.underruns() == 1 && g.buffering());
        CHECK(g.Next(20, false) == 0);  // not a scrap: waits for 50
        CHECK(g.Next(49, false) == 0);
        CHECK(g.underruns() == 1);
        CHECK(g.Next(50, false) == 10 && !g.buffering());
        CHECK(g.Next(3, false) == 0 && g.underruns() == 2);
        CHECK(g.Next(3, true) == 3);  // the stream ended: what is left plays
        g.Reset();
        CHECK(!g.started() && g.underruns() == 0 && g.Next(60, false) == 0);
    }
    {  // nothing at all: done at once
        PlayoutGate g(100, 50, 10);
        CHECK(g.Next(0, true) == 0 && !g.started());
    }
}

static void TestSplitFirstSentence() {
    auto first = [](const char* t, size_t min = 0) {
        std::string s(t);
        size_t at = SplitFirstSentence(s, min);
        return at ? s.substr(0, at) : std::string();
    };
    CHECK(first("Hello there. How are you?") == "Hello there. ");
    CHECK(first("Wow! That is great.") == "Wow! ");
    CHECK(first("Really?! Yes.") == "Really?! ");
    CHECK(first("One sentence only.").empty());
    CHECK(first("Trailing spaces.   ").empty());
    CHECK(first("No terminator at all").empty());
    CHECK(first("It costs 3.5 dollars. Cheap!") == "It costs 3.5 dollars. ");
    CHECK(first("Use e.g. a fork. Or a spoon.") == "Use e.g. a fork. ");
    CHECK(first("I met Mr. Smith today. He waved.") == "I met Mr. Smith today. ");
    CHECK(first("Dr. Who and J. K. Rowling met. Fun.") == "Dr. Who and J. K. Rowling met. ");
    CHECK(first("Apples, pears, etc. are fruit. Yes.") == "Apples, pears, etc. are fruit. ");
    CHECK(first("He said \"stop.\" Then he left.") == "He said \"stop.\" ");
    CHECK(first("(Really.) Then go.") == "(Really.) ");
    CHECK(first("Well... maybe later.") == "Well... ");
    CHECK(first("Well\xE2\x80\xA6 maybe later.") == "Well\xE2\x80\xA6 ");
    CHECK(first("\xE4\xBD\xA0\xE5\xA5\xBD\xE3\x80\x82\xE5\x86\x8D\xE8\xA7\x81") == "\xE4\xBD\xA0\xE5\xA5\xBD\xE3\x80\x82");
    CHECK(first("Version 2.0.1 is out. Update now.") == "Version 2.0.1 is out. ");
    CHECK(first("Hi! How are you today? Good.", 10) == "Hi! How are you today? ");  // short first: one more
    CHECK(first("Hi! Ok.", 10).empty());
    CHECK(first("Done. :)").empty());  // nothing worth a second request
}

static void TestTalkMotion() {
    const float dt = 0.033f;
    {  // silence: no motion, ever
        TalkMotion m;
        for (int i = 0; i < 100; ++i) {
            TalkPose p = m.Update(dt, 0);
            CHECK(p.lift == 0 && p.stretch == 0 && p.rock == 0 && !p.blink);
        }
        CHECK(!m.active());
    }
    {  // louder syllables lift and stretch more; moves stay small and smooth
        TalkMotion soft, loud;
        TalkPose ps, pl;
        for (int i = 0; i < 10; ++i) {
            ps = soft.Update(dt, 0.3f);
            pl = loud.Update(dt, 0.9f);
        }
        CHECK(pl.lift > ps.lift && ps.lift > 0);
        CHECK(pl.stretch > ps.stretch && pl.stretch <= TalkMotion::kStretch);
        CHECK(pl.lift <= TalkMotion::kLiftPx);
        TalkMotion m;
        float prev = 0, max_step = 0;
        for (int i = 0; i < 60; ++i) {
            TalkPose p = m.Update(dt, (i / 4) % 2 ? 1.0f : 0.1f);  // choppy syllables
            max_step = std::max(max_step, std::fabs(p.lift - prev));
            prev = p.lift;
            CHECK(std::fabs(p.rock) <= TalkMotion::kRockPx);
        }
        CHECK(max_step < TalkMotion::kLiftPx * 0.5f);  // low-passed: no jumps
    }
    {  // the head rocks while speech goes on, and everything settles to zero after it
        TalkMotion m;
        float rmin = 0, rmax = 0;
        for (int i = 0; i < 150; ++i) {  // 5 s of speech
            TalkPose p = m.Update(dt, 0.6f);
            rmin = std::min(rmin, p.rock);
            rmax = std::max(rmax, p.rock);
        }
        CHECK(rmax > 1.0f && rmin < -1.0f);
        TalkPose p;
        for (int i = 0; i < 150; ++i) p = m.Update(dt, 0);
        CHECK(p.lift == 0 && p.stretch == 0 && p.rock == 0 && !m.active());
    }
    {  // a blink at a pause after a phrase; not at short gaps, not too often
        TalkMotion m;
        int blinks = 0;
        auto run = [&](float level, float secs) {
            for (float t = 0; t < secs; t += dt) blinks += m.Update(dt, level).blink;
        };
        run(0.7f, 0.5f);
        run(0, 0.5f);
        CHECK(blinks == 0);  // too short a phrase
        run(0.7f, 0.6f);
        run(0, 0.1f);        // a gap between words
        run(0.7f, 0.6f);
        CHECK(blinks == 0);
        run(0, 0.5f);        // the phrase ends
        CHECK(blinks == 1);
        run(0.7f, 1.0f);
        run(0, 0.4f);        // right away again: too soon
        CHECK(blinks == 1);
        run(0.7f, 1.5f);
        run(0, 0.4f);
        CHECK(blinks == 2);
    }
}

int main() {
    TestRibbon();
    TestThemeCode();
    TestAccessories();
    TestMusePairingVectors();
    TestPomodoro();
    TestTimerClock();
    TestAlarm();
    TestSfx();
    TestFaces();
    TestTicTacToeUnbeatable();
    TestExpressionNames();
    TestTouchGestures();
    TestDoubleTap();
    TestVoiceEndpoint();
    TestMotionDetector();
    TestMood();
    TestNap();
    TestWifiArgs();
    TestHoneycomb();
    TestTimeZones();
    TestTtsStream();
    TestPlayoutGate();
    TestSplitFirstSentence();
    TestTalkMotion();
    if (g_failures) {
        std::printf("%d check(s) failed\n", g_failures);
        return 1;
    }
    std::printf("All pet core tests passed\n");
    return 0;
}
