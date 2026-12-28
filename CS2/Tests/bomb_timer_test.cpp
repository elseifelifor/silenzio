// Checks for Misc/BombTimer.h: pure planted-C4 logic and formatting.
#include <cmath>
#include <cstdio>
#include <cstring>
#include "Silenzio/Misc/BombTimer.h"

using namespace Silenzio::BombTimer;
static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)
static bool near(double a, double b) { return std::fabs(a - b) < 1e-6; }

int main() {
    // Absent.
    {
        Input in{};
        Status s = Evaluate(in);
        CHECK(s.state == State::Absent && !s.valid);
    }
    // Planted: remaining = blowTime - curtime, low-time highlight under 5 s.
    {
        Input in{}; in.planted = true; in.curtime = 100.0; in.blowTime = 140.0;
        Status s = Evaluate(in);
        CHECK(s.state == State::Planted && s.valid);
        CHECK(near(s.remaining, 40.0) && !s.lowTime && !s.defuseWillFail);
    }
    {
        Input in{}; in.planted = true; in.curtime = 100.0; in.blowTime = 104.0;
        Status s = Evaluate(in);
        CHECK(s.state == State::Planted && s.lowTime && near(s.remaining, 4.0));
    }
    // Explosion at/after blow time.
    {
        Input in{}; in.planted = true; in.curtime = 140.0; in.blowTime = 140.0;
        Status s = Evaluate(in);
        CHECK(s.state == State::Exploded && s.valid && near(s.remaining, 0.0));
    }
    // Defusing without kit: 10 s length; 3 s elapsed => 7 s left.
    {
        Input in{}; in.planted = true; in.curtime = 100.0; in.blowTime = 140.0;
        in.beingDefused = true; in.hasDefuser = false;
        in.defuseLength = 10.0; in.defuseCountDown = 107.0; // 7 s left
        Status s = Evaluate(in);
        CHECK(s.state == State::Defusing && near(s.remaining, 7.0) && !s.defuseWillFail);
        CHECK(near(ConsistentDefuseLength(false, 10.0), 10.0));
        CHECK(near(ConsistentDefuseLength(false, 5.0), 10.0)); // wrong length -> kit-correct value
    }
    // Defusing with kit: 5 s length; 2 s elapsed => 3 s left.
    {
        Input in{}; in.planted = true; in.curtime = 100.0; in.blowTime = 140.0;
        in.beingDefused = true; in.hasDefuser = true;
        in.defuseLength = 5.0; in.defuseCountDown = 103.0;
        Status s = Evaluate(in);
        CHECK(s.state == State::Defusing && near(s.remaining, 3.0));
        CHECK(near(ConsistentDefuseLength(true, 5.0), 5.0));
        CHECK(near(ConsistentDefuseLength(true, 10.0), 5.0));
    }
    // Inconsistent length/countdown with kit flag: recovered with the kit duration.
    {
        Input in{}; in.planted = true; in.curtime = 100.0; in.blowTime = 140.0;
        in.beingDefused = true; in.hasDefuser = true;
        in.defuseLength = 10.0; in.defuseCountDown = 106.0; // 4 s elapsed at 10s scale
        Status s = Evaluate(in);
        CHECK(s.state == State::Defusing && near(s.remaining, 1.0));
    }
    // Missing defuseLength: countdown clamped to kit duration.
    {
        Input in{}; in.planted = true; in.curtime = 100.0; in.blowTime = 140.0;
        in.beingDefused = true; in.hasDefuser = true;
        in.defuseLength = 0.0; in.defuseCountDown = 103.0;
        Status s = Evaluate(in);
        CHECK(near(s.remaining, 3.0));
    }
    // Defuse finishes before explosion.
    {
        Input in{}; in.planted = true; in.curtime = 100.0; in.blowTime = 140.0;
        in.beingDefused = true; in.hasDefuser = false;
        in.defuseLength = 10.0; in.defuseCountDown = 100.0;
        Status s = Evaluate(in);
        CHECK(s.state == State::Defused && s.valid);
    }
    // Not enough time: explosion priority even while defusing (10 s at 4 s left).
    {
        Input in{}; in.planted = true; in.curtime = 100.0; in.blowTime = 104.0;
        in.beingDefused = true; in.hasDefuser = false;
        in.defuseLength = 10.0; in.defuseCountDown = 110.0;
        Status s = Evaluate(in);
        CHECK(s.state == State::Defusing && s.defuseWillFail);
        CHECK(near(s.remaining, 4.0) && s.lowTime);
    }
    // Cancel defuse (bomb still planted, no longer defusing) -> normal planted timer.
    {
        Input in{}; in.planted = true; in.curtime = 100.0; in.blowTime = 115.0;
        Status s = Evaluate(in);
        CHECK(s.state == State::Planted && near(s.remaining, 15.0));
    }
    // End-of-round statuses.
    {
        Input in{}; in.defused = true;
        CHECK(Evaluate(in).state == State::Defused);
        Input in2{}; in2.exploded = true;
        CHECK(Evaluate(in2).state == State::Exploded);
    }
    // Formatting 0:05.3 and friends.
    {
        char buf[32];
        FormatTime(5.3, buf, sizeof(buf));
        CHECK(std::strcmp(buf, "0:05.3") == 0);
        FormatTime(5.299, buf, sizeof(buf));
        CHECK(std::strcmp(buf, "0:05.2") == 0);
        FormatTime(10.0, buf, sizeof(buf));
        CHECK(std::strcmp(buf, "0:10.0") == 0);
        FormatTime(65.4, buf, sizeof(buf));
        CHECK(std::strcmp(buf, "1:05.4") == 0);
        FormatTime(-3.0, buf, sizeof(buf));
        CHECK(std::strcmp(buf, "0:00.0") == 0);
    }
    // Labels are non-empty for every active state.
    CHECK(StatusLabel(State::Planted, true)[0] != '\0');
    CHECK(StatusLabel(State::Defusing, false)[0] != '\0');
    CHECK(StatusLabel(State::Absent, true)[0] == '\0');

    // Bomb site (plant) propagation + sanitization + labels.
    {
        Input in{}; in.planted = true; in.curtime = 100.0; in.blowTime = 130.0;
        in.bombSite = 0;
        Status a = Evaluate(in);
        CHECK(a.bombSite == 0);
        in.bombSite = 1;
        Status b = Evaluate(in);
        CHECK(b.bombSite == 1);
        in.bombSite = 7; // invalid -> unknown, never draws garbage
        Status x = Evaluate(in);
        CHECK(x.bombSite == -1);
        in.bombSite = -5;
        CHECK(Evaluate(in).bombSite == -1);
        CHECK(std::strcmp(SiteLabel(0, true), "ПЛЕНТ A") == 0);
        CHECK(std::strcmp(SiteLabel(1, false), "PLANT B") == 0);
        CHECK(SiteLabel(-1, true)[0] == '\0');
        // Also works in defusing/defused states.
        Input d{}; d.planted = true; d.curtime = 100.0; d.blowTime = 140.0;
        d.beingDefused = true; d.hasDefuser = true; d.defuseLength = 5.0;
        d.defuseCountDown = 103.0; d.bombSite = 1;
        CHECK(Evaluate(d).bombSite == 1);
    }

    std::printf(g_fail ? "bomb_timer_test: %d FAILED\n" : "bomb_timer_test: all passed\n", g_fail);
    return g_fail ? 1 : 0;
}
