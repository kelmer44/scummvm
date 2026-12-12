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

#ifndef COMET_POINTCLICK_H
#define COMET_POINTCLICK_H

#include "common/array.h"
#include "common/rect.h"

namespace Comet {

class CometEngine;
struct SceneItem;

// Optional mouse control on top of the original one. The cursor shows what a left click will do at the
// mouse position: take an item, leave by an exit, or walk into one of the rectangles the room's scripts
// test the hero against and then look or talk there. A right click chooses a verb to use instead.
class PointClick {
public:
	PointClick(CometEngine *vm);
	void reset();
	// Called once per game tick; returns a walk direction to hold for this tick, or 0
	int update();
	// The name of the item under the mouse, drawn above the cursor
	void drawHoverLabel();
	// Shows the chosen verb, or what is under the mouse, as the cursor; false if there is nothing to show
	bool setHoverCursor();

private:
	enum Goal { kGoalNone, kGoalWalk, kGoalItem, kGoalExit, kGoalZone };
	enum Icon { kIconNone, kIconTalk, kIconGet, kIconUse, kIconLook, kIconWalk, kIconExit, kIconCount };

	// What a click at a point is aimed at
	struct Target {
		SceneItem *item = nullptr;
		int exitDirection = 0;
		bool isZone = false;
		Common::Rect zone;
		// The verb to apply there, as a verb bar entry
		int action = -1;
		Icon icon = kIconNone;
	};

	CometEngine *_vm;
	Goal _goal;
	// The walk destination as the actor took it, to tell our walk from one a script started
	Common::Point _walkDest;
	Common::Point _itemPos;
	int _itemIndex;
	// The chosen verb and the one to apply when the current walk ends, as verb bar entries
	int _verb, _action;
	Common::Point _clickPos;
	Common::Rect _zone;
	bool _cursorShown;
	int _exitDirection;
	// The legs of the current walk and the next one to start
	Common::Array<Common::Point> _legs;
	uint _nextLeg;
	// How often the walk was planned again because something got in the way
	int _replans;
	int _attempt;
	int _ticks, _stuckTicks;
	Common::Point _lastPos;
	int16 _moduleNumber, _sceneNumber;

	void handleClick(int x, int y);
	void nextVerb();
	void applyAction();
	void faceClick();
	bool walkTo(int x, int y);
	bool isStuck();
	bool planWalk();
	int rateSpot(const Common::Point &pos) const;
	bool walkNextLeg();
	void giveUp();
	int directionSeeingItem() const;
	void actOnItem(int direction);
	SceneItem *findItem(int x, int y) const;
	Target findTarget(int x, int y) const;
	bool isHeroInZone() const;
	void arriveInZone();
	void showCursor(Icon icon);
};

} // End of namespace Comet

#endif
