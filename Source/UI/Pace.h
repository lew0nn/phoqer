#pragma once
// Decides whether a room moves fully or only a little. Once a second it gets: how much of the whole PC the window's drawing took,
// how many of the wanted pictures were really shown, and whether the second says anything (nobody dragging, no notes).
struct Pace
{
    enum Level { full, minimal };
    static constexpr double budget = 0.011, tooFew = 0.85;         // 1.1 % of the whole PC on the window's own thread, about 2 % with the graphics driver's; less than 85 % of the pictures shown
    static constexpr int patience = 4;                             // a bad second counts 2, a good one takes 1 away: two bad ones in a row, or good and bad in turn for a while
    Level level = full;

    void open(bool startMinimal) { level = startMinimal ? minimal : full; bad = 0; warmUp = true; left = wait = 10; }
    Level second(double shareOfPC, double shown, bool tells, bool soundAtItsLimit)
    {
        if (soundAtItsLimit) { if (level == full) fall(); return level; }     // the sound comes first
        if (level == minimal)                                      // something else may have kept the PC busy: after 10 seconds it tries again, and each time that goes wrong it waits three times as long
        {
            if (--left <= 0) { level = full; bad = 0; warmUp = true; }
            return level;
        }
        if (warmUp) { warmUp = false; return level; }              // the first second loads the pictures
        const bool over = (tells && shareOfPC > budget) || shown < tooFew;
        if (over) bad += 2; else if (tells && bad > 0) --bad;
        if (bad >= patience) fall();
        return level;
    }
private:
    void fall() { level = minimal; left = wait; wait = wait < 200 ? wait * 3 : 600; }
    int bad = 0, left = 10, wait = 10; bool warmUp = true;
};
