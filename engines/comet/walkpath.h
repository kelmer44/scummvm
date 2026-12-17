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

#ifndef COMET_WALKPATH_H
#define COMET_WALKPATH_H

#include "common/array.h"
#include "common/rect.h"

namespace Comet {

class Actors;
class Scene;

// A search of a room's floor for the point and click option. The game itself only walks straight at a spot
// and steps round what it bumps into, which often never gets there. This finds every spot the hero can reach
// and, for each, the legs to it: straight lines along one axis, which the game's own walking follows exactly.
class WalkPath {
public:
	WalkPath(Scene *scene, Actors *actors);
	// The grid runs through the start, moved by the shift. A floor strip a pixel or two wide is only on the
	// rows or columns of one of the shifts. Squeezing lets the hero go where he fits with no room to spare,
	// which a strip as narrow as he is needs
	void search(const Common::Point &start, int deltaX, int deltaY, const Common::Point &shift = Common::Point(0, 0), bool squeeze = false);
	int getSpotCount() const { return _spots.size(); }
	Common::Point getSpot(int index) const { return toPoint(_spots[index].cell); }
	// The length of the way there, with a surcharge for each turn
	int getCost(int index) const { return _spots[index].cost; }
	// How many zones that act on their own the way to a spot steps into
	int getTriggerCount(int index) const { return _spots[index].cost / kTriggerCost; }
	// The ends of the legs to a spot, in walking order
	void getLegs(int index, Common::Array<Common::Point> &legs) const;

private:
	static const int kStep = 2, kColumns = 160, kRows = 100, kCellCount = kColumns * kRows;
	static const int kDirections = 4;
	// Far longer than any way round a room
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
	// Whether the hero fits at a spot with some room to spare
	// With a walker's direction, the floor and the screen's sides are only checked as walking that way does
	bool isFree(const Common::Point &pos, int margin, int walkerDirection = 0) const;
};

} // End of namespace Comet

#endif
