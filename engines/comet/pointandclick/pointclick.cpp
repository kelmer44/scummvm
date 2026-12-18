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

#include "comet/pointandclick/pointclick.h"
#include "comet/actor.h"
#include "comet/comet.h"
#include "comet/input.h"
#include "comet/pointandclick/pathfinding.h"
#include "comet/pointandclick/pointclick_hotspots.h"
#include "comet/scene.h"
#include "common/system.h"

namespace Comet {

// The traced shapes in use
struct HotspotTables {
	Common::Array<HotspotPoint> points;
	Common::Array<HotspotShape> shapes;
	Common::Array<HotspotArea> areas;
	Common::Array<HotspotItem> items;
	Common::Array<HotspotExit> exits;
};

static HotspotTables &hotspotTables() {
	static HotspotTables tables;
	return tables;
}

static int shapesHit(int firstShape, int shapeCount, int x, int y);

static void useBuiltInHotspots() {
	hotspotTables().points.clear();
	hotspotTables().shapes.clear();
	hotspotTables().areas.clear();
	hotspotTables().items.clear();
	hotspotTables().exits.clear();
	for (uint i = 0; i < ARRAYSIZE(kHotspotPoints); i++)
		hotspotTables().points.push_back(kHotspotPoints[i]);
	for (uint i = 0; i < ARRAYSIZE(kHotspotShapes); i++)
		hotspotTables().shapes.push_back(kHotspotShapes[i]);
	for (uint i = 0; i < ARRAYSIZE(kHotspotAreas); i++)
		hotspotTables().areas.push_back(kHotspotAreas[i]);
	for (uint i = 0; i < ARRAYSIZE(kHotspotItems); i++)
		hotspotTables().items.push_back(kHotspotItems[i]);
	for (uint i = 0; i < ARRAYSIZE(kHotspotExits); i++)
		hotspotTables().exits.push_back(kHotspotExits[i]);
}

// Gives up on a walk that keeps bouncing off an obstacle
static const int kMaxWalkTicks = 200;
// or that no longer gets anywhere
static const int kStuckTicks = 30;
// How often one click's walk may be planned again before giving up
static const int kMaxReplans = 3;
// How long to keep walking into an exit once there
static const int kMaxExitTicks = 40;
// A second click this soon and this close to the first is a double click
static const uint32 kDoubleClickTime = 400;
static const int kDoubleClickDistance = 8;
// How close to an exit a click still counts, where nothing else is there
static const int kExitMargin = 10;

PointClick::PointClick(CometEngine *vm) : _vm(vm), _lastClickTime(0), _moduleNumber(-1), _sceneNumber(-1) {
	useBuiltInHotspots();
	reset();
}

void PointClick::reset() {
	_goal = kGoalNone;
	_exitDirection = 0;
	_exitTicks = 0;
	_legs.clear();
	_nextLeg = 0;
	_replans = 0;
	_ticks = 0;
	_stuckTicks = 0;
}

int PointClick::update() {
	Common::Point click;
	const bool clicked = _vm->_input->takeClick(click);
	Actor *hero = _vm->_actors->getActor(0);

	// Scene changes, text, menus and scripted movement end whatever was asked for
	if (_goal != kGoalNone && (_vm->getCurrentModule() != _moduleNumber || _vm->getCurrentScene() != _sceneNumber ||
		hero->_value6 == 4 || _vm->_input->getBlockedInput() == 0x0F))
		reset();

	if (!_vm->isKeyInputEnabled() || _vm->_input->getBlockedInput() == 0x0F) {
		if (_goal != kGoalNone && (hero->_walkStatus & 3))
			hero->stopWalking();
		reset();
		return 0;
	}

	if (clicked)
		handleClick(click.x, click.y);

	if (_goal == kGoalNone)
		return 0;

	// The arrow keys take over
	if (_vm->_input->getKeyDirection() != 0) {
		hero->stopWalking();
		reset();
		return 0;
	}

	if (hero->_walkStatus & 3) { // Parker is still walking
		const bool detour = (hero->_walkStatus & 4) != 0;
		const Common::Point dest(detour ? hero->_savedWalkDestX : hero->_walkDestX, detour ? hero->_savedWalkDestY : hero->_walkDestY);
		if (dest != _walkDest) {
			// A differnt dest means a script is walking the hero now
			reset();
			return 0;
		}
		// Scripts may block single directions; the walk must not go where the keys could not
		static const int kDirectionBits[5] = { 0, 1, 8, 2, 4 };
		if ((_vm->_input->getBlockedInput() & kDirectionBits[hero->_direction]) || ++_ticks > kMaxWalkTicks || isStuck()) {
			giveUp();
		} else if (detour) {
			// Something is in the way, a character who moved for instance
			hero->stopWalking();
			if (++_replans > kMaxReplans || !planWalk())
				giveUp();
		}
		return 0;
	}

	if (_nextLeg < _legs.size() && walkNextLeg())
		return 0;

	// The walk has ended
	if (_goal == kGoalExit) {
		// Only push on if the walk got there; otherwise the direction would lead somewhere else
		if (ABS(hero->_x - _walkDest.x) <= 16 && ABS(hero->_y - _walkDest.y) <= 16 && ++_exitTicks <= kMaxExitTicks) {
			_walkDest = Common::Point(hero->_x, hero->_y);
			return _exitDirection;
		}
	}
	reset();
	return 0;
}

void PointClick::handleClick(int x, int y) {
	Actor *hero = _vm->_actors->getActor(0);

	// A walk a script started is left alone
	if (_goal == kGoalNone && (hero->_walkStatus & 3))
		return;

	// A second click on the way out being walked to takes the hero straight to it
	const uint32 now = _vm->_system->getMillis();
	const bool again = _goal == kGoalExit && now - _lastClickTime <= kDoubleClickTime &&
		ABS(x - _lastClickPos.x) <= kDoubleClickDistance && ABS(y - _lastClickPos.y) <= kDoubleClickDistance;
	const int previousExit = _exitDirection;
	_lastClickTime = now;
	_lastClickPos = Common::Point(x, y);

	reset();
	_clickPos = Common::Point(x, y);
	_moduleNumber = _vm->getCurrentModule();
	_sceneNumber = _vm->getCurrentScene();

	// An exit is pointed at by its own marker, and by the margin around it where nothing nearer is
	_exitDirection = findExit(x, y, 0);
	if (!_exitDirection)
		_exitDirection = findExit(x, y, kExitMargin);
	_goal = _exitDirection ? kGoalExit : kGoalWalk;

	if (!planWalk())
		reset();
	else if (again && _goal == kGoalExit && _exitDirection == previousExit)
		jumpToExit();
}

// Puts the hero where the walk to the way out would have ended, and the next tick pushes on from there
void PointClick::jumpToExit() {
	if (_legs.empty())
		return;
	Actor *hero = _vm->_actors->getActor(0);
	const Common::Point &spot = _legs.back();
	hero->stopWalking();
	hero->_x = spot.x;
	hero->_y = spot.y;
	_nextLeg = _legs.size();
	_walkDest = spot;
}

// How well a spot serves the click, smaller being better
int PointClick::rateSpot(const Common::Point &pos) const {
	return ABS(pos.x - _clickPos.x) + ABS(pos.y - _clickPos.y);
}

// Finds the best spot the hero can reach and starts towards it
bool PointClick::planWalk() {
	Actor *hero = _vm->_actors->getActor(0);
	Pathfinding path(_vm->_scene, _vm->_actors);
	path.search(Common::Point(hero->_x, hero->_y), hero->_deltaX, hero->_deltaY);

	// The spots come nearest first, which settles equal ratings
	int best = -1, bestRating = 0;
	for (int i = 0; i < path.getSpotCount(); i++) {
		const int rating = rateSpot(path.getSpot(i));
		if (best < 0 || rating < bestRating) {
			best = i;
			bestRating = rating;
		}
	}
	if (best < 0)
		return false;

	path.getLegs(best, _legs);
	// Should the search not get away from where the hero stands, the game's own walking may
	if (path.getSpotCount() <= 1) {
		_legs.clear();
		_legs.push_back(_clickPos);
	}
	_nextLeg = 0;
	if (!walkNextLeg()) {
		// Already there: the next tick finishes the job
		_walkDest = Common::Point(hero->_x, hero->_y);
	}
	return true;
}

bool PointClick::walkNextLeg() {
	while (_nextLeg < _legs.size()) {
		const Common::Point &leg = _legs[_nextLeg++];
		if (walkTo(leg.x, leg.y))
			return true;
	}
	return false;
}

// Ends a walk that does not get anywhere
void PointClick::giveUp() {
	_vm->_actors->getActor(0)->stopWalking();
	reset();
}

bool PointClick::isStuck() {
	Actor *hero = _vm->_actors->getActor(0);
	if (++_stuckTicks < kStuckTicks)
		return false;
	// An obstacle can leave the hero turning on the spot, so look at the ground covered, not at each step
	const bool stuck = ABS(hero->_x - _lastPos.x) <= 3 && ABS(hero->_y - _lastPos.y) <= 3;
	_lastPos = Common::Point(hero->_x, hero->_y);
	_stuckTicks = 0;
	return stuck;
}

bool PointClick::walkTo(int x, int y) {
	Actor *hero = _vm->_actors->getActor(0);
	_ticks = 0;
	_stuckTicks = 0;
	_lastPos = Common::Point(hero->_x, hero->_y);
	// Asking for a walk that turns out to need none would cancel the change back to the standing pose
	// that an earlier leg's end has asked for
	const int status = hero->_status;
	if (!hero->startWalkToXY(x, y)) {
		hero->_status = status;
		return false;
	}
	_walkDest = Common::Point(hero->_walkDestX, hero->_walkDestY);
	return true;
}

// Whether a point is inside a traced shape, its outline included
static bool shapeContains(const HotspotShape &shape, int x, int y) {
	const HotspotPoint *points = hotspotTables().points.begin() + shape.firstPoint;
	bool inside = false;
	for (int i = 0, j = shape.pointCount - 1; i < shape.pointCount; j = i++) {
		const HotspotPoint &a = points[i], &b = points[j];
		const int cross = (b.x - a.x) * (y - a.y) - (b.y - a.y) * (x - a.x);
		if (!cross && x >= MIN(a.x, b.x) && x <= MAX(a.x, b.x) && y >= MIN(a.y, b.y) && y <= MAX(a.y, b.y))
			return true;
		// Count the edges to the right of the point
		if ((a.y > y) != (b.y > y) && (cross > 0) == (b.y > a.y))
			inside = !inside;
	}
	return inside;
}

// The area of the box around the first of the shapes holding a point, -1 if none does
static int shapesHit(int firstShape, int shapeCount, int x, int y) {
	for (int i = firstShape; i < firstShape + shapeCount; i++) {
		const HotspotShape &shape = hotspotTables().shapes[i];
		if (!shapeContains(shape, x, y))
			continue;
		const HotspotPoint *points = hotspotTables().points.begin() + shape.firstPoint;
		int left = points->x, right = points->x, top = points->y, bottom = points->y;
		for (int j = 1; j < shape.pointCount; j++) {
			left = MIN<int>(left, points[j].x);
			right = MAX<int>(right, points[j].x);
			top = MIN<int>(top, points[j].y);
			bottom = MAX<int>(bottom, points[j].y);
		}
		return (right - left + 1) * (bottom - top + 1);
	}
	return -1;
}

// The direction of the way out at a point. An exit with traced shapes is pointed at by those, and by its own
// marker and the margin around it otherwise
int PointClick::findExit(int x, int y, int margin) const {
	const Scene *scene = _vm->_scene;
	for (uint i = 0; i < scene->getExitCount(); i++) {
		const SceneExitItem &exit = scene->getExit(i);
		const HotspotExit *traced = nullptr;
		for (uint j = 0; j < hotspotTables().exits.size() && !traced; j++) {
			const HotspotExit &h = hotspotTables().exits[j];
			if (h.shapeCount && h.module == _vm->getCurrentModule() && h.scene == _vm->getCurrentScene() &&
				h.direction == exit.directionIndex && h.toModule == exit.moduleNumber && h.toScene == exit.sceneNumber &&
				h.x1 == exit.x1 && h.x2 == exit.x2)
				traced = &h;
		}
		if (traced) {
			if (shapesHit(traced->firstShape, traced->shapeCount, x, y) >= 0)
				return exit.directionIndex;
			continue;
		}
		int x1, y1, x2, y2;
		scene->getExitRect(i, x1, y1, x2, y2);
		if (exit.directionIndex == 3)
			y1 = MIN(y1, 198);
		if (x >= x1 - margin && x <= x2 + margin && y >= y1 - margin && y <= y2 + margin)
			return exit.directionIndex;
	}
	return 0;
}

} // End of namespace Comet
