// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 ra2-decomp contributors
#pragma once

#ifdef RA2_MODERN_BUILD

#include "_astar.h"
#include "astar.h"
#include "coord.h"
#include "facing.hh"

#include <cstdint>

class FootClass;

struct MTFlowRequest {
	static constexpr int MAX_MOVES = 24;
	FootClass * Foot{nullptr};
	Cell Source{0, 0};
	Cell Dest{0, 0};
	int PathOffset{0};
	AStarClass::ObstacleAvoidanceType Avoidance{AStarClass::AVOIDANCE_NONE};
	bool Solved{false};
	PathStruct OutPath{};
	FacingType Moves[MAX_MOVES]{};
	unsigned int Heights[MAX_MOVES]{};
};

// Generation-stamped reverse Dijkstra flow-field solver for clustered path queries.
class MTFlowField
{
public:
	static void Solve_Batch(MTFlowRequest * reqs, int count);
	static void Notify_Map_Reset(void);
	static void Notify_Map_Replaced(void);
	static void Shutdown(void);

	static std::uint64_t Stat_Clusters_Built(void);
	static std::uint64_t Stat_Requests_Solved(void);
	static std::uint64_t Stat_Fallback_Special(void);
	static std::uint64_t Stat_Fallback_Local(void);
	static std::uint64_t Stat_Nodes_Settled(void);
	static void Reset_Stats(void);
};

#endif // RA2_MODERN_BUILD
