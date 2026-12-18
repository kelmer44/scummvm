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

#include "comet/pointandclick/pathfinding.h"
#include "comet/actor.h"
#include "comet/scene.h"

namespace Comet {

// Cost of each turn, rising it makes the result produce fewer turns in the path
static const int kTurnCost = 4;

Pathfinding::Pathfinding(Scene *scene, Actors *actors) : _scene(scene), _actors(actors), _deltaX(0), _deltaY(0) {
}

Common::Point Pathfinding::toPoint(int cell) const {
	return Common::Point(_origin.x + (cell % kColumns) * kStep, _origin.y + (cell / kColumns) * kStep);
}

bool Pathfinding::isFree(const Common::Point &pos, int margin, int walkerDirection) const {
	if (pos.x < 0 || pos.x > 319 || pos.y < 0 || pos.y > 199)
		return false;
	Common::Rect box(pos.x - _deltaX - margin, pos.y - _deltaY - margin, pos.x + _deltaX + margin, MIN(pos.y + margin, 199));
	Common::Rect obstacle;
	// The floor's upper line and the screen's sides, as walking up, right and left meet them
	if (walkerDirection) {
		if (_scene->checkCollisionWithBounds(box, walkerDirection))
			return false;
	} else if (_scene->checkCollisionWithBounds(box, 1) || _scene->checkCollisionWithBounds(box, 2) ||
		_scene->checkCollisionWithBounds(box, 4)) {
		return false;
	}
	return !_scene->checkCollisionWithBlockingRects(box, obstacle) && !_actors->checkCollisionWithActors(0, box, obstacle);
}

uint32 Pathfinding::getTriggers(const Common::Point &pos) const {
	// With a pixel to spare to prevent accidental trigger
	return _scene->getTriggersAt(Common::Rect(pos.x - _deltaX - 1, pos.y - _deltaY - 1, pos.x + _deltaX + 1, pos.y + 1));
}

// A shortest path search from the start over every spot; a state is a spot and the direction it was entered in
void Pathfinding::search(const Common::Point &parkerPos, int deltaX, int deltaY, const Common::Point &shift, bool squeeze) {
	static const int kOffsets[kDirections] = { -kColumns, 1, kColumns, -1 };

	_deltaX = deltaX;
	_deltaY = deltaY;
	// The grid runs through the start, so that every leg is exactly along one axis. A shifted start is
	// a pixel from where Parker stands, which the walk to the first leg's end makes up for
	const Common::Point start(CLIP(parkerPos.x + shift.x, 0, 319), CLIP(parkerPos.y + shift.y, 0, 199));
	_origin = Common::Point(start.x % kStep, start.y % kStep);
	const int startCell = CLIP<int>(start.y / kStep, 0, kRows - 1) * kColumns + CLIP<int>(start.x / kStep, 0, kColumns - 1);

	Common::Array<int32> costs(kCellCount * kDirections, 0x7FFFFFFF);
	_parents.clear();
	_parents.resize(kCellCount * kDirections);
	Common::Array<bool> listed(kCellCount, false);
	_spots.clear();

	// The states still to expand, by cost: all steps are small whole numbers
	Common::Array<Common::Array<int32> > queue(1);
	for (int direction = 0; direction < kDirections; direction++) {
		costs[startCell * kDirections + direction] = 0;
		_parents[startCell * kDirections + direction] = -1;
		queue[0].push_back(startCell * kDirections + direction);
	}

	for (uint cost = 0; cost < queue.size(); cost++) {
		for (uint i = 0; i < queue[cost].size(); i++) {
			const int state = queue[cost][i];
			if (costs[state] != (int32)cost)
				continue;
			const int cell = state / kDirections;
			if (!listed[cell]) {
				listed[cell] = true;
				const Spot spot = { cell, (int)cost, state };
				_spots.push_back(spot);
			}

			// Parker standing against something may leave it without the room to spare
			const bool tight = !isFree(toPoint(cell), 1);
			// Entering a room can leave Parker above the floor's upper line or against the side of the screen,
			// from where the game still lets it walk away
			const bool outside = tight && !isFree(toPoint(cell), 0);
			const uint32 triggers = getTriggers(toPoint(cell));
			for (int direction = 0; direction < kDirections; direction++) {
				const int column = cell % kColumns;
				if ((direction == 1 && column == kColumns - 1) || (direction == 3 && column == 0))
					continue;
				const int next = cell + kOffsets[direction];
				if (next < 0 || next >= kCellCount)
					continue;
				uint nextCost = cost + 1 + (direction != state % kDirections && cell != startCell ? kTurnCost : 0);
				// Going through one is left for when there is no other way
				for (uint32 entered = getTriggers(toPoint(next)) & ~triggers; entered; entered &= entered - 1)
					nextCost += kTriggerCost;
				const int nextState = next * kDirections + direction;
				// The walker numbers up, right, down and left from 1
				if ((int32)nextCost >= costs[nextState] || !isFree(toPoint(next), tight || squeeze ? 0 : 1, outside ? direction + 1 : 0))
					continue;
				// The walker also stops on the pixels between two spots, where the floor's upper line may differ
				const Common::Point from = toPoint(cell), to = toPoint(next);
				const Common::Point middle((from.x + to.x) / 2, (from.y + to.y) / 2);
				const Common::Rect box(middle.x - _deltaX, middle.y - _deltaY, middle.x + _deltaX, middle.y);
				if (_scene->checkCollisionWithBounds(box, direction + 1))
					continue;
				costs[nextState] = nextCost;
				_parents[nextState] = state;
				if (nextCost >= queue.size())
					queue.resize(nextCost + 1);
				queue[nextCost].push_back(nextState);
			}
		}
	}
}

void Pathfinding::getLegs(int index, Common::Array<Common::Point> &legs) const {
	Common::Array<int32> states;
	for (int state = _spots[index].state; state >= 0; state = _parents[state])
		states.push_back(state);

	// A leg ends where the direction changes, and at the spot itself
	legs.clear();
	for (int i = (int)states.size() - 2; i >= 0; i--)
		if (i == 0 || states[i - 1] % kDirections != states[i] % kDirections)
			legs.push_back(toPoint(states[i] / kDirections));
}

} // End of namespace Comet
