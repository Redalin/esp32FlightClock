#pragma once

#include "config.h"

static constexpr size_t MAX_TRACKED_FLIGHTS = 8;

struct FlightInfo {
  bool active = false;
  char callsign[16] = {0};
  char registration[12] = {0};
  char aircraftType[8] = {0};
  char origin[8] = {0};
  char destination[8] = {0};
  int32_t altitudeFt = 0;
  int32_t verticalRateFpm = 0;
  float speedKnots = 0.0f;
  float trackDeg = 0.0f;
  float distanceKm = 0.0f;
  float bearingDeg = 0.0f;
  int displayIndex = 1;
  int totalInRange = 0;
  unsigned long lastSeenMs = 0;
};

struct FlightList {
  FlightInfo items[MAX_TRACKED_FLIGHTS];
  size_t count = 0;
  int totalInRange = 0;
};

namespace Flights {
  bool fetchAll(const AppConfig& cfg, FlightList& out);
  bool fetchClosest(const AppConfig& cfg, FlightInfo& out);
  void resetConnection();
}
