// Copyright (c) Piet Wauters 2026
#ifndef POOL_NODE_ROLE_H
#define POOL_NODE_ROLE_H

#include <Arduino.h>

#include <Preferences.h>

enum class PoolNodeRole : uint8_t {
  STANDALONE = 0,
  MASTER = 1,
  SLAVE = 2,
};

inline PoolNodeRole readPoolNodeRole(Preferences &preferences) {
  String value = preferences.getString("PoolRole", "STANDALONE");
  value.toUpperCase();
  if (value == "MASTER") return PoolNodeRole::MASTER;
  if (value == "SLAVE") return PoolNodeRole::SLAVE;
  return PoolNodeRole::STANDALONE;
}

inline const char *poolNodeRoleName(PoolNodeRole role) {
  switch (role) {
    case PoolNodeRole::MASTER: return "MASTER";
    case PoolNodeRole::SLAVE: return "SLAVE";
    case PoolNodeRole::STANDALONE:
    default: return "STANDALONE";
  }
}

#endif // POOL_NODE_ROLE_H
