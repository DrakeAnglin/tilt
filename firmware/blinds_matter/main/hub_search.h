// Searching: the controller has lost the Tilt Hub (Thread role under child) and looks for it less and less often, to
// save the battery. Pure logic with no ESP-IDF in it, so it is tested on the Mac (test/logic_test.cpp); hub_link.h
// hubTick runs it once a second and passes "Thread on" / "Thread off" to the chip (hub_chip.h threadOn).
//
// The rule, from the moment the hub is lost:
//   1. Eager, SEARCH_EAGER_MS: Thread stays on and OpenThread's own attach runs untouched (a hub restart or update).
//   2. Then Thread off (and its interface, so the radio is off too), and one try at each step: SEARCH_STEP1_TRIES
//      tries SEARCH_STEP1_MS apart, SEARCH_STEP2_TRIES tries SEARCH_STEP2_MS apart, then every SEARCH_CAP_MS for as long
//      as it takes. Steps are from the start of one try to the start of the next.
//   3. A try: Thread on for SEARCH_TRY_MS, then off again unless it joined.
//   4. A wake (the controller woke for its own reasons: a motor start, a Manual move seen, input power connected)
//      while Thread is off starts one try at once. The step stays, at most one wake try every SEARCH_WAKE_MS, and the
//      next planned try is one step after the wake try.
//   5. Joined: the search ends and is forgotten. The next loss starts with the eager minutes again.
// The same steps pace the status push that the hub does not answer (hub_link.h hubTick), with its own ceiling.
#pragma once
#include <cstdint>

const uint32_t SEARCH_EAGER_MS = 120000;         // the first 2 minutes: OpenThread's own fast tries
const uint32_t SEARCH_EAGER_GAP_MS = 5000;       // the status push's gap in those minutes
const uint32_t SEARCH_STEP1_MS = 60000;
const int SEARCH_STEP1_TRIES = 3;
const uint32_t SEARCH_STEP2_MS = 300000;
const int SEARCH_STEP2_TRIES = 3;
const uint32_t SEARCH_CAP_MS = 900000;           // at most 15 minutes between tries: the rejoin is inside 15 minutes
const uint32_t SEARCH_TRY_MS = 8000;             // one try: Thread on this long
const uint32_t SEARCH_WAKE_MS = 60000;           // at most one wake try this often
// From this long with no answer on, every gap is the ceiling.
const uint32_t SEARCH_LAST_STEP_AT = SEARCH_EAGER_MS + SEARCH_STEP1_TRIES * SEARCH_STEP1_MS + SEARCH_STEP2_TRIES * SEARCH_STEP2_MS;

// How long to wait before the next try, after `quiet` ms with no answer: SEARCH_EAGER_GAP_MS in the eager minutes,
// then the steps, then capMs.
inline uint32_t searchGapMs(uint32_t quiet, uint32_t capMs) {
  if (quiet < SEARCH_EAGER_MS) return SEARCH_EAGER_GAP_MS;
  if (quiet < SEARCH_EAGER_MS + SEARCH_STEP1_TRIES * SEARCH_STEP1_MS) return SEARCH_STEP1_MS;
  if (quiet < SEARCH_LAST_STEP_AT) return SEARCH_STEP2_MS;
  return capMs;
}

struct HubSearch {
  enum Ask { NONE, ON, OFF };                    // what tick asks of Thread
  // Once a second. joined: the Thread role is child or above.
  Ask tick(uint32_t now, bool joined) {
    if (joined) { *this = HubSearch(); return NONE; }
    if (!lost) { lost = true; lostAt = now; }
    if (now - lostAt > SEARCH_LAST_STEP_AT) lostAt = now - SEARCH_LAST_STEP_AT;   // every step the ceiling from here: the clock may run on for ever
    if (onReq) { onReq = false; return ON; }
    if (!off) {
      if (now - lostAt < SEARCH_EAGER_MS) return NONE;
      off = true;
      step = searchGapMs(SEARCH_EAGER_MS, SEARCH_CAP_MS);
      nextAt = lostAt + SEARCH_EAGER_MS + step;
      return OFF;
    }
    if (trying) {
      if (now - tryAt < SEARCH_TRY_MS) return NONE;
      trying = false;
      return OFF;
    }
    if (wakeReq) {
      wakeReq = false;
      wakeTried = true; wakeAt = now;
      nextAt = now + step;
      return startTry(now);
    }
    if ((int32_t)(now - nextAt) < 0) return NONE;
    step = searchGapMs(nextAt - lostAt, SEARCH_CAP_MS);
    nextAt += step;
    if ((int32_t)(now - nextAt) >= 0) nextAt = now + step;   // ticks were missed: never tries back to back
    return startTry(now);
  }
  // The controller woke for its own reasons: one try at once, if Thread is off and no wake try ran in the last minute.
  void wake(uint32_t now) {
    if (off && !trying && (!wakeTried || now - wakeAt >= SEARCH_WAKE_MS)) wakeReq = true;
  }
  // A network was just set: Thread on (it may be off) and the eager minutes again.
  void restart(uint32_t now) {
    bool wasOff = off && !trying;
    *this = HubSearch();
    lost = true; lostAt = now;
    onReq = wasOff;
  }
  // The step in minutes, for the log line: 0 while joined or eager.
  int stepMin() const { return off ? (int)(step / 60000) : 0; }

 private:
  Ask startTry(uint32_t now) { trying = true; tryAt = now; return ON; }
  bool lost = false, off = false, trying = false, onReq = false, wakeReq = false, wakeTried = false;
  uint32_t lostAt = 0, nextAt = 0, tryAt = 0, wakeAt = 0, step = 0;
};
