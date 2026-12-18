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
#include "comet/scene.h"

namespace Comet {

// Gives up on a walk that keeps bouncing off an obstacle
static const int kMaxWalkTicks = 200;
// or that no longer gets anywhere
static const int kStuckTicks = 30;
// How often one click's walk may be planned again before giving up
static const int kMaxReplans = 3;

PointClick::PointClick(CometEngine *vm) : _vm(vm), _moduleNumber(-1), _sceneNumber(-1) {
	reset();
}

void PointClick::reset() {
	_goal = kGoalNone;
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
	reset();
	return 0;
}

void PointClick::handleClick(int x, int y) {
	Actor *hero = _vm->_actors->getActor(0);

	// A walk a script started is left alone
	if (_goal == kGoalNone && (hero->_walkStatus & 3))
		return;

	reset();
	_clickPos = Common::Point(x, y);
	_moduleNumber = _vm->getCurrentModule();
	_sceneNumber = _vm->getCurrentScene();
	_goal = kGoalWalk;
	if (!planWalk())
		reset();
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

} // End of namespace Comet
