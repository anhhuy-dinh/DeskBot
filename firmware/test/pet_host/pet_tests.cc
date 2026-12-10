// Minimal self-contained test runner (no external framework).
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <random>

#include "expressions.h"
#include "mood.h"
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

    // Holding still for 5 s opens the settings (after the long-press reaction).
    t.Press(233, 233, 0);
    CHECK(t.Poll(800) == TouchGesture::LongPress);
    CHECK(t.HeldStillMs(2500) == 2500);
    CHECK(t.Poll(4900) == TouchGesture::None);
    CHECK(t.Poll(5000) == TouchGesture::Hold);
    CHECK(t.Poll(5100) == TouchGesture::None);  // once per press
    CHECK(t.Release(233, 233, 5200) == TouchGesture::None);

    // Drifting away cancels the settings hold.
    t.Press(233, 233, 0);
    t.Poll(800);
    t.Move(300, 233, 1500);
    CHECK(t.HeldStillMs(2000) == 0);
    CHECK(t.Poll(5000) == TouchGesture::None);
    t.Release(300, 233, 5100);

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
    CHECK(pink >= 0 && BuiltinTheme(pink).ribbon);
    CHECK(!BuiltinTheme(0).ribbon);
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

int main() {
    TestRibbon();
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
    if (g_failures) {
        std::printf("%d check(s) failed\n", g_failures);
        return 1;
    }
    std::printf("All pet core tests passed\n");
    return 0;
}
