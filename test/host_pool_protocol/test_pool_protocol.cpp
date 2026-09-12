#include "PoolControlProtocol.h"
#include <cassert>
#include <cstring>

int main() {
  PoolControl::Message assignment{};
  PoolControl::initialize(assignment, PoolControl::MessageKind::ASSIGN_BOUT,
                          7, 42, "P1", 5, 8);
  assignment.flightNumber = 1;
  assignment.boutId = 2;
  assignment.leftFencerId = 1;
  assignment.rightFencerId = 10;
  assignment.status = PoolControl::BoutStatus::ASSIGNED;

  assert(PoolControl::isValid(assignment));
  assert(PoolControl::isForPiste(assignment, 8));
  assert(!PoolControl::isForPiste(assignment, 5));
  assert(std::strcmp(assignment.poolId, "P1") == 0);

  assignment.version = 99;
  assert(!PoolControl::isValid(assignment));

  assignment.version = PoolControl::PROTOCOL_VERSION;
  assignment.targetPisteId = PoolControl::BROADCAST_PISTE_ID;
  assert(!PoolControl::isValid(assignment));
  return 0;
}
