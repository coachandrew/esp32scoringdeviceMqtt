#ifndef PCARD_UNDO_HISTORY_H
#define PCARD_UNDO_HISTORY_H

class PCardUndoHistory {
public:
  struct Snapshot {
    unsigned int scoreLeft;
    unsigned int scoreRight;
    int cardLeft;
    int cardRight;
    long timerMs;
  };

  void invalidate() { valid = false; }

  void record(const Snapshot &before, const Snapshot &after) {
    const bool firstRed = before.cardLeft == 0 && before.cardRight == 0 &&
      after.cardLeft == 2 && after.cardRight == 2 &&
      after.scoreLeft >= before.scoreLeft && after.scoreLeft - before.scoreLeft <= 1 &&
      after.scoreRight >= before.scoreRight && after.scoreRight - before.scoreRight <= 1;
    const bool black = before.cardLeft == 2 && before.cardRight == 2 &&
      after.cardLeft == 4 && after.cardRight == 4 &&
      after.scoreLeft == before.scoreLeft && after.scoreRight == before.scoreRight;
    valid = (firstRed || black) && after.timerMs == 0;
    if (valid) {
      previous = before;
      expected = after;
    }
  }

  bool matches(const Snapshot &current) const {
    return valid && current.scoreLeft == expected.scoreLeft &&
        current.scoreRight == expected.scoreRight &&
      current.cardLeft == expected.cardLeft && current.cardRight == expected.cardRight &&
      current.timerMs == expected.timerMs;
  }

  bool consume(const Snapshot &current, Snapshot &result) {
    if (!matches(current)) return false;
    result = previous;
    invalidate();
    return true;
  }

private:
  bool valid = false;
  Snapshot previous = {};
  Snapshot expected = {};
};

#endif