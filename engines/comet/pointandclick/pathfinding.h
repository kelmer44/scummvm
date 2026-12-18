/* ScummVM - Graphic Adventure Engine
 *
 * ScummVM is the legal property of its developers, whose names
 * are too numerous to list here. Please refer to the COPYRIGHT
 * file distributed with this source distribution.
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 *
 */

#ifndef COMET_PATHFINDING_H
#define COMET_PATHFINDING_H

#include "common/array.h"
#include "common/rect.h"

namespace Comet {

class Actors;
class Scene;

// Finds the ways the hero can walk across a room, for the point and click option. The game itself only walks
// straight at a spot and steps round what it bumps into, which often never gets there.
//
// The room's floor is covered with a grid of 2 pixel cells, lined up so that one cell is where the hero
// stands. A search spreads out from that cell, one step up, right, down or left at a time, always continuing
// from the cheapest place reached so far. What a path costs:
//  - 1 for each step,
//  - a few more for each turn, so that paths with few turns win over staircase patterns,
//  - a lot more for each script zone that acts on its own (e.g. a door or the pits in the maze), so that such a
//    zone is only crossed when there is no other way.
// A step is only taken where the hero's box fits; it stays clear of the screen's sides, obstacles and other
// characters.
//
class Pathfinding {
public:
	Pathfinding(Scene *scene, Actors *actors);
	// Searches from the start on a grid of 2 pixel cells. deltaX and deltaY are the hero's half width and height.
	// A strip of floor only a pixel or two wide can fall between the grid lines and be missed.
	// The hero is normally kept a pixel clear of obstacles on every side.
	void search(const Common::Point &start, int deltaX, int deltaY, const Common::Point &shift = Common::Point(0, 0), bool squeeze = false);
	int getSpotCount() const { return _spots.size(); }
	Common::Point getSpot(int index) const { return toPoint(_spots[index].cell); }
	// How many auto triggered script zones the way to a spot steps into
	int getTriggerCount(int index) const { return _spots[index].cost / kTriggerCost; }
	// The ends of the legs to a spot, in walking order
	void getLegs(int index, Common::Array<Common::Point> &legs) const;

private:
	static const int kStep = 2, kColumns = 160, kRows = 100, kCellCount = kColumns * kRows;
	static const int kDirections = 4;
	// Have the trigger cost a lot so the algo avoids it
	static const int kTriggerCost = 2000;

	struct Spot {
		int cell;
		int cost;
		// The cell and direction state it was first reached in
		int state;
	};

	Scene *_scene;
	Actors *_actors;
	Common::Point _origin;
	int _deltaX, _deltaY;
	Common::Array<Spot> _spots;
	// The state each cell and direction pair was reached from, -1 for the start
	Common::Array<int32> _parents;

	Common::Point toPoint(int cell) const;
	uint32 getTriggers(const Common::Point &pos) const;
	// Whether the hero fits at a spot with some room to spare. With a walker's direction, the floor and the
	// screen's sides are only checked as walking that way does
	bool isFree(const Common::Point &pos, int margin, int walkerDirection = 0) const;
};

} // End of namespace Comet

#endif
