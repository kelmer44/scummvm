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

namespace Graphics {
struct Surface;
}

namespace Comet {

class CometEngine;
struct SceneItem;
struct ScriptZone;

// The kind of a traced area standing for a door: a walk-into or a wait-for-the-hero zone whose script goes on to
// another scene
static const int kDoorKind = 4;

// A traced hotspot of the current room and what it stands for, for the console's view
struct TracedHotspot {
	// A ScriptZone::Kind, -1 for an item, or -2 for an exit
	int kind;
	int itemIndex;
	// The script zone, or the box of the item
	Common::Rect target;
	// Whether it can be pointed at now
	bool active;
	int firstShape, shapeCount;
};

// Optional mouse control on top of the original one. The cursor shows what a left click will do at the
// mouse position: take an item, leave by an exit, or walk into one of the rectangles the room's scripts
// test the hero against and then look or talk there. Where more than one thing can be done at a point, a
// right click goes through them; elsewhere it does nothing.
class PointClick {
public:
	PointClick(CometEngine *vm);
	// Reads the traced shapes again from hotspots.txt, if there is one in the game or extra path; returns whether it was read
	static bool reloadHotspots();
	// All traced hotspots of the current room
	static void getTracedHotspots(const CometEngine *vm, Common::Array<TracedHotspot> &hotspots);
	// Draws the shapes that can be pointed at now, each joined to and numbered like its zone or item
	static void drawDebugHotspots(CometEngine *vm);
	void reset();
	// Called once per game tick; returns a walk direction to hold for this tick, or 0
	int update();
	// The name of the item under the mouse, drawn above the cursor
	void drawHoverLabel();
	// Shows what a click would do as the cursor; false if there is nothing to show
	bool setHoverCursor();
	// An item taken from the inventory screen follows the mouse until it is used or put away
	void holdItem(int itemIndex) { _heldItem = itemIndex; }
	void dropItem() { _heldItem = -1; }
	// A click on the hero asks for the inventory, which the main loop opens
	bool takeInventoryRequest() { const bool asked = _inventoryRequested; _inventoryRequested = false; return asked; }
	bool isHoldingItem() const { return _heldItem >= 0; }
	// Whether the hero is free to be told what to do, so that the right button picks among actions
	bool isChoosing() const;

private:
	enum Goal { kGoalNone, kGoalWalk, kGoalItem, kGoalExit, kGoalZone, kGoalCharacter };
	enum Icon { kIconNone, kIconTalk, kIconGet, kIconLook, kIconWalk, kIconExit, kIconBag, kIconCount };

	// One thing a click at a point can do
	struct Target {
		// The item, its place and whether there is one
		bool isItem = false;
		int itemIndex = -1;
		Common::Point itemPos;
		int actorIndex = 0;
		int exitDirection = 0;
		bool isZone = false;
		Common::Rect zone;
		// The verb to apply there, as a verb bar entry
		int action = -1;
		Icon icon = kIconNone;

		bool operator==(const Target &other) const {
			return isItem == other.isItem && itemIndex == other.itemIndex && actorIndex == other.actorIndex &&
				exitDirection == other.exitDirection && isZone == other.isZone && zone == other.zone && icon == other.icon;
		}
	};
	typedef Common::Array<Target> TargetList;

	CometEngine *_vm;
	Goal _goal;
	// The walk destination as the actor took it, to tell our walk from one a script started
	Common::Point _walkDest;
	Common::Point _itemPos;
	int _itemIndex;
	// The verb to apply when the current walk ends, as a verb bar entry
	int _action;
	Common::Point _clickPos;
	Common::Rect _zone;
	int _actorIndex;
	// The hotspot last pointed at and which of its actions is chosen
	TargetList _hotspot;
	uint _choice;
	bool _cursorShown;
	int _heldItem;
	bool _inventoryRequested;
	int _exitDirection;
	// When and where the last click was, to tell a double click
	uint32 _lastClickTime;
	// A direction a click stands in for the arrow key of, and for how many more ticks
	int _steerBits, _steerTicks;
	Common::Point _lastClickPos;
	// The legs of the current walk and the next one to start
	Common::Array<Common::Point> _legs;
	uint _nextLeg;
	// How often the walk was planned again because something got in the way
	int _replans;
	// How often the hero was pushed on into an exit
	int _exitTicks;
	int _ticks, _stuckTicks;
	Common::Point _lastPos;
	int16 _moduleNumber, _sceneNumber;
	// An item just used and for how many more ticks to go on using it while a script holds the hero
	int _repeatItem, _repeatTicks;

	void handleClick(int x, int y);
	void jumpToExit();
	void steer(int cursorDirection);
	void getTargets(int x, int y, TargetList &targets) const;
	// What a click at a point does, going back to the first action on coming to another hotspot
	Target chooseTarget(int x, int y);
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
	const SceneItem *findItem(int x, int y) const;
	int findExit(int x, int y, int margin) const;
	// The smallest zone of a kind pointed at, or null
	const ScriptZone *findZone(int x, int y, int kind, bool tracedOnly = false) const;
	bool isHeroInZone() const;
	void arriveInZone();
	bool isPoseChanging() const;
	int findCharacter(int x, int y) const;
	void arriveAtCharacter();
	// Where the arrow and the picture go in the cursor, the arrow's tip being its hot spot
	enum CursorSide { kSideLeft = 1, kSideAbove = 2, kSideCount = 4 };
	struct CursorLayout {
		Common::Point arrow, picture;
		int width, height;
	};
	int getCursorSide() const;
	CursorLayout getCursorLayout(int side, int pictureWidth, int pictureHeight) const;
	void showCursor(Icon icon);
	Graphics::Surface *createPicture(Icon icon) const;
	// The held item as the cursor, with the arrow where it can be used
	void showItemCursor(bool onTarget);
	// What the held item would be used on at a point; false if nothing is there
	bool getUseTarget(int x, int y, Target &target) const;
};

} // End of namespace Comet

#endif
