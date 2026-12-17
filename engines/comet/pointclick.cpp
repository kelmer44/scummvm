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

#include "comet/pointclick.h"
#include "comet/actor.h"
#include "comet/animationmgr.h"
#include "comet/comet.h"
#include "comet/comet_gui.h"
#include "comet/dialog.h"
#include "comet/graphics.h"
#include "comet/input.h"
#include "comet/inventory.h"
#include "comet/pointclick_hotspots.h"
#include "comet/resource.h"
#include "comet/scene.h"
#include "comet/screen.h"
#include "comet/talktext.h"
#include "comet/walkpath.h"
#include "common/file.h"
#include "common/system.h"
#include "common/tokenizer.h"
#include "graphics/cursorman.h"
#include "graphics/palette.h"
#include "graphics/paletteman.h"

namespace Comet {

// A traced area of this kind stands for a door: a walk-into or a wait-for-the-hero zone whose script goes on to another scene
static const int kDoorKind = 4;

static bool isDoorZone(const ScriptZone &zone) {
	return zone.kind == ScriptZone::kOther || zone.kind == ScriptZone::kTrigger;
}

// The traced shapes in use: the built-in ones, or those of a hotspots.txt in the game's extra path
// while they are still being traced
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

// Lines of "A module scene kind x1 y1 x2 y2 | x y x y ... | ...", "I module scene item x y | ..." and
// "E module scene direction toModule toScene x1 x2 | ..."
bool PointClick::reloadHotspots() {
	useBuiltInHotspots();
	Common::File file;
	if (!file.open("hotspots.txt"))
		return false;
	hotspotTables().points.clear();
	hotspotTables().shapes.clear();
	hotspotTables().areas.clear();
	hotspotTables().items.clear();
	hotspotTables().exits.clear();
	while (!file.eos()) {
		const Common::String line = file.readLine();
		Common::Array<int> head;
		bool isItem = line.hasPrefix("I "), isArea = line.hasPrefix("A "), isExit = line.hasPrefix("E ");
		if (!isItem && !isArea && !isExit)
			continue;
		const uint firstShape = hotspotTables().shapes.size();
		Common::StringTokenizer parts(line.substr(2), "|");
		bool first = true;
		for (Common::String part = parts.nextToken(); !part.empty(); part = parts.nextToken()) {
			Common::StringTokenizer numbers(part, " ");
			Common::Array<int> values;
			for (Common::String n = numbers.nextToken(); !n.empty(); n = numbers.nextToken())
				values.push_back(atoi(n.c_str()));
			if (first) {
				head = values;
				first = false;
				continue;
			}
			HotspotShape shape = { (uint16)hotspotTables().points.size(), (uint16)(values.size() / 2) };
			for (uint i = 0; i + 1 < values.size(); i += 2) {
				HotspotPoint point = { (int16)values[i], (int16)values[i + 1] };
				hotspotTables().points.push_back(point);
			}
			hotspotTables().shapes.push_back(shape);
		}
		const uint16 count = hotspotTables().shapes.size() - firstShape;
		if (isArea && head.size() == 7) {
			HotspotArea area = { (byte)head[0], (byte)head[1], (byte)head[2], (int16)head[3], (int16)head[4], (int16)head[5],
				(int16)head[6], (uint16)firstShape, count };
			hotspotTables().areas.push_back(area);
		} else if (isExit && head.size() == 7) {
			HotspotExit exit = { (byte)head[0], (byte)head[1], (byte)head[2], (byte)head[3], (byte)head[4], (int16)head[5], (int16)head[6],
				(uint16)firstShape, count };
			hotspotTables().exits.push_back(exit);
		} else if (isItem && head.size() == 5) {
			HotspotItem item = { (byte)head[0], (byte)head[1], (byte)head[2], (int16)head[3], (int16)head[4], (uint16)firstShape, count };
			hotspotTables().items.push_back(item);
		}
	}
	return true;
}

// Gives up on a walk that keeps bouncing off an obstacle
static const int kMaxWalkTicks = 200;
// or that no longer gets anywhere
static const int kStuckTicks = 30;
// How often one click's walk may be planned again
static const int kMaxReplans = 3;
// How long to keep walking into an exit once there
static const int kMaxExitTicks = 40;
// How long an item used goes on being used while a script holds the hero, and how long the script has to take him
static const int kRepeatTicks = 300;
static const int kRepeatWait = 50;
// A second click this soon and this close to the first is a double click
static const uint32 kDoubleClickTime = 400;
static const int kDoubleClickDistance = 8;
// How long a click stands in for an arrow key
static const int kSteerTicks = 4;
static const int kNoVerb = GuiCommandBar::kCBANone;
// The cursor: the arrow, with a picture below and to the right of it
static const int kArrowSize = 16, kIconOffset = 10;
// The largest picture that goes with the arrow
static const int kMaxPictureWidth = 32, kMaxPictureHeight = 18;
// Our own pictures for the cursor. '.' is see-through, the other letters are those of kArtColors
static const char *const kTalkArt[] = {
	"...KKKKKKKKKKKK...",
	".KKCCCCCCCCCCCCKK.",
	".KCCCCCCCCCCCCCCK.",
	"KCCCCCCCCCCCCCCCCK",
	"KCCKKCCCKKCCCKKCCK",
	"KCCKKCCCKKCCCKKCCK",
	"KCCCCCCCCCCCCCCCCK",
	".KCCCCCCCCCCCCCCK.",
	".KKCCCCCCCCCCCCKK.",
	"...KKCCCKKKKKKK...",
	"....KCCK..........",
	"...KCCK...........",
	"...KCK............",
	"...KK.............",
};
static const char *const kHandArt[] = {
	"..KKK.............",
	".KToKKKK..........",
	"KToHHHhhoKK.......",
	"KooHhhhhhHUK......",
	"KToHhhhhhhhHK.....",
	".KToHhhhhhhhHK....",
	"..KToSHHhHhHhhK...",
	"...KToSHHoHHoHhK..",
	"....KUoHHThHThHhK.",
	".....KToHUhSUhSUhK",
	".....KSHUhHUhHUhHK",
	"......KoHUhSUhHUhK",
	"......KSHUhHUhHKK.",
	".....KTHUhHUhHUK..",
	"......KKKKKKKKK...",
};
static const char *const kEyeArt[] = {
	".....VVVVVVVV.....",
	"..VVVUUUUUUUUVVV..",
	".VUU..........UUV.",
	"..................",
	"....TTTTTTTTTT....",
	"..TTHHhhhhhhHHTT..",
	".THHkkkkkkkkkkHHT.",
	".kkkkwnBBBBnwkkkk.",
	"kkWWWnBWkkBBnWWWkk",
	".kwWWnBBkkBBnWWwk.",
	"..kwwwnbbbbnwwwk..",
	"...TkkwnnnnwkkT...",
	"....SSTTTTTTSS....",
};
static const char *const kExitArt[] = {
	".KKKKKKKKKK.......",
	".KDDDDDDDDK.......",
	".KDMMMMMMDK.......",
	".KDMLLLLMDK..KK...",
	".KDMLMMLMDK..KGK..",
	".KDMLLLLMDKKKKGGK.",
	".KDMMMMMMDKGGGGGGK",
	".KDMMMMGGDKGGGGGGK",
	".KDMMMMMMDKKKKGGK.",
	".KDMLLLLMDK..KGK..",
	".KDMLMMLMDK..KK...",
	".KDMLLLLMDK.......",
	".KDMMMMMMDK.......",
	".KKKKKKKKKKK......",
};
static const char *const kSatchelArt[] = {
	"......KKKKKK......",
	".....KDDDDDDK.....",
	"....KDK....KDK....",
	"....KDK....KDK....",
	"..KKKKKKKKKKKKKK..",
	".KLLLLLLLLLLLLLLK.",
	"KLMMMMMMMMMMMMMMMK",
	"KMMMMMMMMMMMMMMMDK",
	"KMMMMMMKGGKMMMMMDK",
	"KDDDDDDKGGKDDDDDDK",
	"KMMMMMMMKKMMMMMMDK",
	"KMMMMMMMMMMMMMMMDK",
	"KMMMMMMMMMMMMMMDDK",
	".KDDDDDDDDDDDDDDK.",
	"..KKKKKKKKKKKKKK..",
};
struct ArtColor {
	char letter;
	byte r, g, b;
};
static const ArtColor kArtColors[] = {
	{ 'K', 36, 16, 8 }, { 'D', 112, 52, 16 }, { 'M', 172, 88, 28 },
	{ 'L', 228, 148, 72 }, { 'G', 244, 212, 40 }, { 'C', 244, 228, 192 },
	{ 'W', 255, 252, 244 }, { 'w', 207, 196, 196 }, { 'B', 60, 112, 200 },
	{ 'b', 130, 190, 240 }, { 'n', 24, 44, 100 }, { 'k', 35, 22, 18 },
	{ 'h', 255, 227, 207 }, { 'H', 255, 187, 147 }, { 'S', 255, 143, 79 },
	{ 'o', 235, 103, 23 }, { 'T', 183, 79, 0 }, { 'U', 147, 59, 0 },
	{ 'V', 95, 39, 0 },
};
// The walking figure of the map, from the icon sprite
static const int kWalkCel = 26;
// The area around a character from which the scripts let the hero talk to it
static const int kTalkRange = 40;
// How close to an exit a click still counts, where nothing else is there
static const int kExitMargin = 10;

PointClick::PointClick(CometEngine *vm) : _vm(vm), _action(kNoVerb), _cursorShown(false), _heldItem(-1), _inventoryRequested(false), _choice(0), _lastClickTime(0), _steerBits(0), _steerTicks(0), _moduleNumber(-1), _sceneNumber(-1), _repeatItem(-1), _repeatTicks(0) {
	reloadHotspots();
	reset();
}

void PointClick::reset() {
	_goal = kGoalNone;
	_itemIndex = -1;
	_actorIndex = 0;
	_action = kNoVerb;
	_exitDirection = 0;
	_attempt = 0;
	_legs.clear();
	_nextLeg = 0;
	_replans = 0;
	_ticks = 0;
	_stuckTicks = 0;
}

int PointClick::update() {
	Common::Point click;
	const bool clicked = _vm->_input->takeClick(click);
	const bool rightClicked = _vm->_input->takeRightClick();
	Actor *hero = _vm->_actors->getActor(0);

	// Some scenes take the hero over at the spot an item is used at, to climb a rope say, and then want it used again
	// by him: a keypress could not be sooner than that, so the item goes on being used until the script is done
	if (_repeatTicks > 0) {
		const bool held = _vm->_input->getBlockedInput() != 0 || (hero->_status == 2 && !(hero->_walkStatus & 3));
		if (_vm->_inventory.getStatus(_repeatItem) < 1 || _vm->_currentModuleNumber != _moduleNumber ||
			_vm->_currentSceneNumber != _sceneNumber || (!held && _repeatTicks < kRepeatTicks - kRepeatWait)) {
			_repeatTicks = 0;
		} else {
			_repeatTicks--;
			if (held && _vm->isKeyInputEnabled()) {
				_vm->_inventory.selectItem(_repeatItem);
				_vm->useCurrentInventoryItem();
			}
		}
	}

	// A script that takes the hero as he steps into the zone the held item was for has seen him arrive: the item is
	// used for him
	if (_goal == kGoalZone && _action == GuiCommandBar::kCBAUseItem && _heldItem >= 0 && _vm->_input->getBlockedInput() == 0x0F &&
		isHeroInZone()) {
		_repeatItem = _heldItem;
		_repeatTicks = kRepeatTicks;
		_vm->_inventory.selectItem(_heldItem);
		dropItem();
		reset();
		return 0;
	}

	// Scene changes, text, menus and scripted movement end whatever was asked for
	if (_goal != kGoalNone && (_vm->_currentModuleNumber != _moduleNumber || _vm->_currentSceneNumber != _sceneNumber ||
		hero->_value6 == 4 || _vm->_input->getBlockedInput() == 0x0F))
		reset();

	if (!_vm->isKeyInputEnabled() || _vm->_input->getBlockedInput() == 0x0F) {
		if (_goal != kGoalNone && (hero->_walkStatus & 3))
			hero->stopWalking();
		reset();
		// A script that holds the hero, on a rope say, takes the arrow keys but not the inventory, so the hero
		// still holds and uses what he carries
		if (clicked && _vm->isKeyInputEnabled() && _vm->_scene->getCharacterBounds(0).contains(click))
			handleClick(click.x, click.y);
		return 0;
	}

	if (_heldItem >= 0 && _vm->_inventory.getStatus(_heldItem) < 1)
		dropItem();

	if (rightClicked && _heldItem >= 0) {
		dropItem();
	} else if (rightClicked) {
		const int x = _vm->_input->getMouseX(), y = _vm->_input->getMouseY();
		chooseTarget(x, y);
		if (_hotspot.size() > 1)
			_choice = (_choice + 1) % _hotspot.size();
	}

	if (clicked)
		handleClick(click.x, click.y);

	if (_steerTicks > 0) {
		_steerTicks--;
		if (hero->_status == 2 && !(_vm->_input->getBlockedInput() & _steerBits))
			_vm->_input->pressArrow(_steerBits);
		else
			_steerTicks = 0;
	}

	if (_goal == kGoalNone)
		return 0;

	// The arrow keys take over
	if (_vm->_input->getKeyDirection() != 0) {
		hero->stopWalking();
		reset();
		return 0;
	}

	if (hero->_walkStatus & 3) {
		const bool detour = (hero->_walkStatus & 4) != 0;
		const Common::Point dest(detour ? hero->_savedWalkDestX : hero->_walkDestX,
			detour ? hero->_savedWalkDestY : hero->_walkDestY);
		if (dest != _walkDest) {
			// A script is walking the hero now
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
	switch (_goal) {
	case kGoalItem: {
		const int direction = directionSeeingItem();
		if (direction)
			actOnItem(direction);
		else
			reset();
		break;
	}
	case kGoalExit:
		// Only push on if the walk got there; otherwise the direction would lead somewhere else
		if (ABS(hero->_x - _walkDest.x) <= 16 && ABS(hero->_y - _walkDest.y) <= 16 && ++_attempt <= kMaxExitTicks) {
			_walkDest = Common::Point(hero->_x, hero->_y);
			return _exitDirection;
		}
		reset();
		break;
	case kGoalZone:
		giveUp();
		return 0;
	case kGoalCharacter:
		// The character may have walked off meanwhile
		if (!_vm->isActorNearActor(0, _actorIndex, kTalkRange, kTalkRange) && ++_replans <= kMaxReplans && planWalk())
			return 0;
		giveUp();
		return 0;
	default:
		if (_action != kNoVerb) {
			faceClick();
			applyAction();
		}
		reset();
		break;
	}
	return 0;
}

void PointClick::drawHoverLabel() {
	if (!_vm->isKeyInputEnabled() || _vm->_input->getBlockedInput() == 0x0F)
		return;

	const int mouseX = _vm->_input->getMouseX(), mouseY = _vm->_input->getMouseY();
	const SceneItem *item = findItem(mouseX, mouseY);
	if (!item)
		return;

	// A name is a list of zero terminated lines ending with '*'
	const byte *name = _vm->_inventoryItemNames->getString(item->itemIndex);
	int lineCount = 0;
	for (const byte *line = name; *line != '*' && lineCount < 3; line += strlen((const char *)line) + 1)
		lineCount++;

	int y = CLIP(mouseY - 6 - lineCount * 8, 1, 198 - lineCount * 8);
	for (int i = 0; i < lineCount; i++, y += 8, name += strlen((const char *)name) + 1) {
		const int width = _vm->_screen->getTextWidth(name);
		const int x = CLIP(mouseX - width / 2, 1, MAX(1, 318 - width));
		_vm->_screen->drawTextOutlined(x, y, name, 7, 0);
	}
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
	// A hero held in a pose by a script, on a ladder say, is moved by the arrow keys alone
	const bool posed = hero->_status == 2 && !(hero->_walkStatus & 3);
	_lastClickTime = now;
	_lastClickPos = Common::Point(x, y);

	reset();
	_clickPos = Common::Point(x, y);
	_moduleNumber = _vm->_currentModuleNumber;
	_sceneNumber = _vm->_currentSceneNumber;

	Target target = chooseTarget(x, y);
	if (_heldItem >= 0) {
		if (_vm->_scene->getCharacterBounds(0).contains(x, y)) {
			// Clicking the hero uses it where he stands
			hero->stopWalking();
			_action = GuiCommandBar::kCBAUseItem;
			applyAction();
			return;
		}
		if (!getUseTarget(x, y, target)) {
			// A way out or plain floor: go there, the item stays in hand
			target.action = kNoVerb;
		}
	}
	_action = target.action;

	if (posed && _heldItem < 0 && !target.isItem && !target.actorIndex && _action != GuiCommandBar::kCBAInventory) {
		steer(_vm->_input->getMouseCursorDirection());
		return;
	}

	if (_action == GuiCommandBar::kCBAInventory) {
		hero->stopWalking();
		_inventoryRequested = true;
		return;
	}

	if (target.isItem) {
		_goal = kGoalItem;
		_itemIndex = target.itemIndex;
		_itemPos = target.itemPos;
		const int direction = directionSeeingItem();
		if (direction) {
			// Already within sight of it
			hero->stopWalking();
			actOnItem(direction);
			return;
		}
	} else if (target.actorIndex) {
		_goal = kGoalCharacter;
		_actorIndex = target.actorIndex;
		if (_vm->isActorNearActor(0, _actorIndex, kTalkRange, kTalkRange)) {
			hero->stopWalking();
			arriveAtCharacter();
			return;
		}
	} else if (target.isZone) {
		_goal = kGoalZone;
		_zone = target.zone;
		// Looking and talking need no walk from inside the zone; a plain walk still goes where clicked
		if (_action != kNoVerb && isHeroInZone()) {
			hero->stopWalking();
			arriveInZone();
			return;
		}
	} else {
		_exitDirection = target.exitDirection;
		_goal = _exitDirection ? kGoalExit : kGoalWalk;
	}

	if (!planWalk())
		reset();
	else if (again && _goal == kGoalExit && _exitDirection == previousExit)
		jumpToExit();
}

// What holding the mouse button down in that direction did in the original, for a click
void PointClick::steer(int cursorDirection) {
	static const int kArrowBits[5] = { 0, 1, 8, 2, 4 };
	reset();
	if (cursorDirection < 1 || cursorDirection > 4)
		return;
	_steerBits = kArrowBits[cursorDirection];
	_steerTicks = kSteerTicks;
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

// How well a spot serves the click, smaller being better, or -1 if not at all
int PointClick::rateSpot(const Common::Point &pos) const {
	Actor *hero = _vm->_actors->getActor(0);

	if (_goal == kGoalItem) {
		const Common::Point old(hero->_x, hero->_y);
		hero->_x = pos.x;
		hero->_y = pos.y;
		const bool seen = directionSeeingItem() != 0;
		hero->_x = old.x;
		hero->_y = old.y;
		// Preferably just below it
		return seen ? ABS(pos.x - _itemPos.x) + ABS(pos.y - (_itemPos.y + 30)) : -1;
	}

	if (_goal == kGoalCharacter) {
		Actor *other = _vm->_actors->getActor(_actorIndex);
		const Common::Rect box(pos.x - hero->_deltaX, pos.y - hero->_deltaY, pos.x + hero->_deltaX, pos.y);
		if (!_vm->rectCompare(box, other->getProximityRect(kTalkRange, kTalkRange)))
			return -1;
		// Preferably beside it or just in front
		return ABS(pos.x - other->_x) + ABS(pos.y - (other->_y + 4));
	}

	if (_goal == kGoalZone) {
		const Common::Rect box(pos.x - hero->_deltaX, pos.y - hero->_deltaY, pos.x + hero->_deltaX, pos.y);
		if (!_vm->rectCompare(_zone, box))
			return -1;
	}

	return ABS(pos.x - _clickPos.x) + ABS(pos.y - _clickPos.y);
}

// Finds the best spot the hero can reach and starts towards it
bool PointClick::planWalk() {
	Actor *hero = _vm->_actors->getActor(0);
	WalkPath path(_vm->_scene, _vm->_actors);

	// What serves the click is looked for on the grid through the hero first, then on grids a pixel off it and with
	// no room to spare, for a strip of floor too narrow for the first. Only a click that needs a particular
	// spot is worth the extra searches
	static const Common::Point kShifts[] = { Common::Point(0, 0), Common::Point(0, 1), Common::Point(1, 0), Common::Point(1, 1) };
	const bool needsSpot = _goal == kGoalZone || _goal == kGoalItem || _goal == kGoalCharacter;
	const int attempts = needsSpot ? 8 : 1;
	int best = -1, bestRating = 0;
	for (int pass = 0; pass < 2 && best < 0; pass++) {
		if (pass == 1) {
			// Nowhere serves, so just come as close to the click as possible
			_goal = kGoalWalk;
			_action = kNoVerb;
			path.search(Common::Point(hero->_x, hero->_y), hero->_deltaX, hero->_deltaY);
		}
		for (int attempt = 0; attempt < (pass == 0 ? attempts : 1) && best < 0; attempt++) {
			if (pass == 0)
				path.search(Common::Point(hero->_x, hero->_y), hero->_deltaX, hero->_deltaY, kShifts[attempt % 4], attempt >= 4);
			for (int i = 0; i < path.getSpotCount(); i++) {
				int rating = rateSpot(path.getSpot(i));
				// Doing something at a spot is not worth setting a door or the like off on the way. A plain walk
				// goes where the click was
				if (rating >= 0 && _goal != kGoalWalk && _goal != kGoalExit)
					rating += path.getTriggerCount(i) * 1000;
				// The spots come nearest first, which settles equal ratings
				if (rating >= 0 && (best < 0 || rating < bestRating)) {
					best = i;
					bestRating = rating;
				}
			}
		}
	}
	if (best < 0)
		return false;

	path.getLegs(best, _legs);
	// Should the search not get away from where the hero stands, the game's own walking may
	if (path.getSpotCount() <= 1) {
		_legs.clear();
		Common::Point dest = _clickPos;
		// A traced hotspot is away from its zone, so head for the zone and not for what was clicked
		if (_goal == kGoalZone) {
			dest.x = CLIP(dest.x, _zone.left, _zone.right);
			dest.y = CLIP(dest.y, _zone.top, _zone.bottom);
		}
		_legs.push_back(dest);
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

// Ends a walk, still doing what was asked if the hero got far enough
void PointClick::giveUp() {
	_vm->_actors->getActor(0)->stopWalking();
	if (_goal == kGoalZone && isHeroInZone())
		arriveInZone();
	else if (_goal == kGoalCharacter && _vm->isActorNearActor(0, _actorIndex, kTalkRange, kTalkRange))
		arriveAtCharacter();
	else
		reset();
}

// Everything a click at a point can do, the first being what it does unless another is chosen
void PointClick::getTargets(int x, int y, TargetList &targets) const {
	targets.clear();

	// Each action is offered once, from the first thing found that takes it
	auto add = [&targets](const Target &target) {
		for (uint i = 0; i < targets.size(); i++)
			if (targets[i].icon == target.icon)
				return;
		targets.push_back(target);
	};

	const Scene *scene = _vm->_scene;
	auto addZone = [&](int kind, int action, Icon icon) {
		const ScriptZone *zone = findZone(x, y, kind);
		if (!zone)
			return;
		Target target;
		target.isZone = true;
		target.zone = zone->rect;
		target.action = action;
		target.icon = icon;
		add(target);
	};
	auto addExit = [&](int margin) {
		Target target;
		target.exitDirection = findExit(x, y, margin);
		target.icon = kIconExit;
		if (target.exitDirection)
			add(target);
	};

	Target item;
	const SceneItem *sceneItem = findItem(x, y);
	if (sceneItem) {
		item.isItem = true;
		item.itemIndex = sceneItem->itemIndex;
		item.itemPos = Common::Point(sceneItem->x, sceneItem->y);
		item.action = GuiCommandBar::kCBAVerbGet;
		item.icon = kIconGet;
		add(item);
	}

	// Talking comes before looking
	const int actorIndex = findCharacter(x, y);
	if (actorIndex) {
		Target target;
		target.actorIndex = actorIndex;
		target.action = GuiCommandBar::kCBAVerbTalk;
		target.icon = kIconTalk;
		add(target);
	}
	// The hero himself holds what he carries. The Lovecraft Museum has no inventory
	if (_vm->getGameID() != GID_MUSEUM && scene->getCharacterBounds(0).contains(x, y)) {
		Target target;
		target.action = GuiCommandBar::kCBAInventory;
		target.icon = kIconBag;
		add(target);
	}
	addZone(ScriptZone::kTalk, GuiCommandBar::kCBAVerbTalk, kIconTalk);
	addExit(0);
	addZone(kDoorKind, kNoVerb, kIconExit);
	addZone(ScriptZone::kLook, GuiCommandBar::kCBAVerbLook, kIconLook);
	if (sceneItem) {
		item.action = GuiCommandBar::kCBAVerbLook;
		item.icon = kIconLook;
		add(item);
	}
	addExit(kExitMargin);
	addZone(ScriptZone::kOther, kNoVerb, kIconWalk);
}

bool PointClick::getUseTarget(int x, int y, Target &target) const {
	// A stand-here zone traced on purpose is where the scripts take the item, so it comes before what is
	// merely looked at there
	const ScriptZone *standZone = findZone(x, y, ScriptZone::kOther, true);
	if (!standZone)
		standZone = findZone(x, y, kDoorKind, true);
	Common::Rect standRect;
	if (standZone) {
		standRect = standZone->rect;
	} else {
		// A script may look at where the hero stands only once the item is being used, so the zone is not
		// there to be found yet; the traced shape alone gives it
		int foundArea = 0;
		for (uint i = 0; i < hotspotTables().areas.size(); i++) {
			const HotspotArea &h = hotspotTables().areas[i];
			if (!h.shapeCount || (h.kind != ScriptZone::kOther && h.kind != kDoorKind) || h.module != _vm->_currentModuleNumber ||
				h.scene != _vm->_currentSceneNumber)
				continue;
			const int area = shapesHit(h.firstShape, h.shapeCount, x, y);
			if (area >= 0 && (standRect.isEmpty() || area < foundArea)) {
				standRect = Common::Rect(h.x1, h.y1, h.x2, h.y2);
				foundArea = area;
			}
		}
	}
	if (!standRect.isEmpty()) {
		target = Target();
		target.isZone = true;
		target.zone = standRect;
		target.action = GuiCommandBar::kCBAUseItem;
		target.icon = kIconWalk;
		return true;
	}
	TargetList targets;
	getTargets(x, y, targets);
	for (uint i = 0; i < targets.size(); i++) {
		if (targets[i].exitDirection || targets[i].action == GuiCommandBar::kCBAInventory)
			continue;
		target = targets[i];
		target.action = GuiCommandBar::kCBAUseItem;
		return true;
	}
	return false;
}

PointClick::Target PointClick::chooseTarget(int x, int y) {
	TargetList targets;
	getTargets(x, y, targets);

	bool same = targets.size() == _hotspot.size();
	for (uint i = 0; same && i < targets.size(); i++)
		same = targets[i] == _hotspot[i];
	if (!same) {
		_hotspot = targets;
		_choice = 0;
	}
	return _choice < _hotspot.size() ? _hotspot[_choice] : Target();
}

bool PointClick::isHeroInZone() const {
	return _vm->isPlayerInZone(_zone.left, _zone.top, _zone.right, _zone.bottom);
}

// A turn or the end of a walk shows from the next animation update. A room script that turns the hero before
// that, even the way he already faces, would cancel it and leave him walking on the spot, so the action waits
bool PointClick::isPoseChanging() const {
	return _vm->_actors->getActor(0)->_status == 1;
}

void PointClick::arriveAtCharacter() {
	const Actor *other = _vm->_actors->getActor(_actorIndex);
	_clickPos = Common::Point(other->_x, other->_y);
	faceClick();
	if (isPoseChanging())
		return;
	applyAction();
	reset();
}

int PointClick::findCharacter(int x, int y) const {
	int found = 0;
	for (int i = 1; i < Scene::kMaxCharacters; i++) {
		// The nearest one to the front where several overlap
		if (_vm->_scene->getCharacterBounds(i).contains(x, y) && _vm->_scene->isTalkActor(i) &&
			(!found || _vm->_actors->getActor(i)->_y > _vm->_actors->getActor(found)->_y))
			found = i;
	}
	return found;
}

void PointClick::arriveInZone() {
	if (_action != kNoVerb) {
		faceClick();
		if (isPoseChanging())
			return;
		applyAction();
	}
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

// The direction to face so that the item is in the line of sight, 0 if none
int PointClick::directionSeeingItem() const {
	Actor *hero = _vm->_actors->getActor(0);
	const int dx = _itemPos.x - hero->_x, dy = _itemPos.y - (hero->_y - 20);
	const int horizontal = dx > 0 ? 2 : 4, vertical = dy > 0 ? 3 : 1;
	const bool wide = ABS(dx) > ABS(dy);
	const int directions[] = { wide ? horizontal : vertical, wide ? vertical : horizontal, hero->_direction };

	const int oldDirection = hero->_direction;
	int found = 0;
	for (int i = 0; i < ARRAYSIZE(directions) && !found; i++) {
		hero->_direction = directions[i];
		SceneItem *item = _vm->_scene->getSceneItemAt(hero->calcSightRect(0, 50));
		if (item && item->itemIndex == _itemIndex)
			found = directions[i];
	}
	hero->_direction = oldDirection;
	return found;
}

void PointClick::actOnItem(int direction) {
	Actor *hero = _vm->_actors->getActor(0);
	hero->setDirection(direction);
	if (isPoseChanging())
		return;
	applyAction();
	_goal = kGoalNone;
}

// The same requests as the verb bar, so the scripts see them too
void PointClick::applyAction() {
	switch (_action) {
	case GuiCommandBar::kCBAVerbTalk:
		_vm->_verbs.requestTalk();
		break;
	case GuiCommandBar::kCBAVerbGet:
		_vm->_verbs.requestGet();
		break;
	case GuiCommandBar::kCBAVerbLook:
		_vm->_verbs.requestLook();
		break;
	case GuiCommandBar::kCBAUseItem:
		if (_heldItem >= 0) {
			_repeatItem = _heldItem;
			_repeatTicks = kRepeatTicks;
			_moduleNumber = _vm->_currentModuleNumber;
			_sceneNumber = _vm->_currentSceneNumber;
			_vm->_inventory.selectItem(_heldItem);
			dropItem();
		}
		_vm->useCurrentInventoryItem();
		break;
	default:
		break;
	}
}

void PointClick::faceClick() {
	Actor *hero = _vm->_actors->getActor(0);
	const int dx = _clickPos.x - hero->_x, dy = _clickPos.y - hero->_y;
	// A click on the spot where the hero ends up says nothing about where to look
	if (ABS(dx) <= 8 && ABS(dy) <= 8)
		return;
	if (ABS(dx) > ABS(dy))
		hero->setDirection(dx > 0 ? 2 : 4);
	else
		hero->setDirection(dy > 0 ? 3 : 1);
}

bool PointClick::isChoosing() const {
	return _vm->isKeyInputEnabled() && _vm->_input->getBlockedInput() != 0x0F;
}

bool PointClick::setHoverCursor() {
	if (_heldItem >= 0 && _vm->isKeyInputEnabled()) {
		const int x = _vm->_input->getMouseX(), y = _vm->_input->getMouseY();
		// With the hero held by a script, only he can be a target
		const bool held = !isChoosing();
		Target target;
		const bool usable = _vm->_scene->getCharacterBounds(0).contains(x, y) || (!held && getUseTarget(x, y, target));
		if (!usable && !held && findExit(x, y, kExitMargin)) {
			showCursor(kIconExit);
		} else {
			showItemCursor(usable);
		}
		_cursorShown = true;
		return true;
	}

	Icon icon = kIconNone;
	if (_vm->isKeyInputEnabled())
		icon = chooseTarget(_vm->_input->getMouseX(), _vm->_input->getMouseY()).icon;

	if (icon == kIconNone) {
		if (_cursorShown)
			_vm->setMouseCursor(0);
		_cursorShown = false;
		return false;
	}

	showCursor(icon);
	_cursorShown = true;
	return true;
}

// The picture goes below and to the right of the arrow, or to the other side where the screen ends there
int PointClick::getCursorSide() const {
	return (_vm->_input->getMouseX() + kIconOffset + kMaxPictureWidth > 320 ? kSideLeft : 0) |
		(_vm->_input->getMouseY() + kIconOffset + kMaxPictureHeight > 200 ? kSideAbove : 0);
}

PointClick::CursorLayout PointClick::getCursorLayout(int side, int pictureWidth, int pictureHeight) const {
	CursorLayout layout;
	if (side & kSideLeft) {
		layout.arrow.x = pictureWidth;
		layout.width = pictureWidth + kArrowSize;
	} else {
		layout.picture.x = kIconOffset;
		layout.width = MAX<int>(kArrowSize, kIconOffset + pictureWidth);
	}
	if (side & kSideAbove) {
		layout.arrow.y = pictureHeight;
		layout.height = pictureHeight + kArrowSize;
	} else {
		layout.picture.y = kIconOffset;
		layout.height = MAX<int>(kArrowSize, kIconOffset + pictureHeight);
	}
	return layout;
}

// The picture that goes with the arrow, colour 0 being see-through
Graphics::Surface *PointClick::createPicture(Icon icon) const {
	const char *const *rows = nullptr;
	int height = 0;
	switch (icon) {
	case kIconTalk:
		rows = kTalkArt;
		height = ARRAYSIZE(kTalkArt);
		break;
	case kIconGet:
		rows = kHandArt;
		height = ARRAYSIZE(kHandArt);
		break;
	case kIconLook:
		rows = kEyeArt;
		height = ARRAYSIZE(kEyeArt);
		break;
	case kIconExit:
		rows = kExitArt;
		height = ARRAYSIZE(kExitArt);
		break;
	case kIconBag:
		rows = kSatchelArt;
		height = ARRAYSIZE(kSatchelArt);
		break;
	default: {
		const AnimationCel *cel = _vm->_iconSprite->getCel(kWalkCel);
		return decompressAnimationCel(cel->getData(), cel->getWidth(), cel->getHeight());
	}
	}

	// Our colours become the nearest ones of the room's palette
	byte palette[256 * 3];
	g_system->getPaletteManager()->grabPalette(palette, 0, 256);
	Graphics::PaletteLookup lookup(palette + 3, 255);
	byte colors[256] = {};
	for (int i = 0; i < ARRAYSIZE(kArtColors); i++)
		colors[(byte)kArtColors[i].letter] = lookup.findBestColor(kArtColors[i].r, kArtColors[i].g, kArtColors[i].b) + 1;

	Graphics::Surface *picture = new Graphics::Surface();
	picture->create(strlen(rows[0]), height, Graphics::PixelFormat::createFormatCLUT8());
	for (int row = 0; row < picture->h; row++)
		for (int column = 0; column < picture->w; column++)
			*(byte *)picture->getBasePtr(column, row) = colors[(byte)rows[row][column]];
	return picture;
}

// The arrow with a picture beside it
void PointClick::showCursor(Icon icon) {
	// Stands in for the sprite data pointer by which the engine knows what the cursor shows
	static const byte kCursorIds[kIconCount * kSideCount] = {};
	const int side = getCursorSide();
	const byte *id = &kCursorIds[icon * kSideCount + side];
	if (_vm->_currCursorSprite == id)
		return;

	Graphics::Surface *picture = createPicture(icon);
	Graphics::Surface *arrow = _vm->_systemMouseCursor->createSurface();
	const CursorLayout layout = getCursorLayout(side, picture->w, picture->h);
	const int width = layout.width;

	// The transparent colour must be one that neither picture uses
	bool used[256] = {};
	for (int row = 0; row < picture->h; row++)
		for (int column = 0; column < picture->w; column++)
			used[*(const byte *)picture->getBasePtr(column, row)] = true;
	for (int row = 0; row < kArrowSize; row++)
		for (int column = 0; column < kArrowSize; column++)
			used[*(const byte *)arrow->getBasePtr(column, row)] = true;
	int transparent = 1;
	while (transparent < 255 && used[transparent])
		transparent++;

	Common::Array<byte> cursor(width * layout.height, transparent);
	for (int row = 0; row < picture->h; row++)
		for (int column = 0; column < picture->w; column++) {
			const byte color = *(const byte *)picture->getBasePtr(column, row);
			if (color != 0)
				cursor[(layout.picture.y + row) * width + layout.picture.x + column] = color;
		}
	// The arrow goes on top
	for (int row = 0; row < kArrowSize; row++)
		for (int column = 0; column < kArrowSize; column++) {
			const byte color = *(const byte *)arrow->getBasePtr(column, row);
			if (color != 0)
				cursor[(layout.arrow.y + row) * width + layout.arrow.x + column] = color;
		}
	CursorMan.replaceCursor(&cursor[0], width, layout.height, layout.arrow.x, layout.arrow.y, transparent);
	_vm->_currCursorSprite = id;

	picture->free();
	delete picture;
	arrow->free();
	delete arrow;
}

void PointClick::showItemCursor(bool onTarget) {
	static const byte kCursorIds[Inventory::kItemCount * (kSideCount + 1)] = {};
	const int side = getCursorSide();
	const byte *id = &kCursorIds[_heldItem * (kSideCount + 1) + (onTarget ? side + 1 : 0)];
	if (_vm->_currCursorSprite == id)
		return;

	// The picture of the inventory screen. Drawing it over two colours tells which pixels are its own
	AnimationFrameList *frameList = _vm->_inventoryItemSprites->getFrameList(_heldItem);
	const int element = frameList->getFrame(0)->getElementIndex();
	Common::Array<byte> saved(320 * 200), first(320 * 200), second(320 * 200);
	_vm->_screen->copyToScreen(&saved[0]);
	for (int pass = 0; pass < 2; pass++) {
		_vm->_screen->fillRect(0, 0, 319, 199, pass);
		_vm->_screen->drawAnimationElement(_vm->_inventoryItemSprites, element, 160, 100);
		_vm->_screen->copyToScreen(pass ? &second[0] : &first[0]);
	}
	_vm->_screen->copyFromScreen(&saved[0]);

	int left = 320, top = 200, right = 0, bottom = 0;
	for (int y = 0; y < 200; y++) {
		for (int x = 0; x < 320; x++) {
			if (first[y * 320 + x] == second[y * 320 + x]) {
				left = MIN(left, x);
				top = MIN(top, y);
				right = MAX(right, x + 1);
				bottom = MAX(bottom, y + 1);
			}
		}
	}
	if (left >= right)
		return;
	const Common::Rect bounds(left, top, right, bottom);

	// Alone the picture sits on the mouse; with the arrow it goes beside it
	CursorLayout layout;
	layout.width = bounds.width();
	layout.height = bounds.height();
	if (onTarget)
		layout = getCursorLayout(side, bounds.width(), bounds.height());
	const int width = layout.width, height = layout.height;
	Graphics::Surface *arrow = _vm->_systemMouseCursor->createSurface();

	bool used[256] = {};
	for (int y = bounds.top; y < bounds.bottom; y++)
		for (int x = bounds.left; x < bounds.right; x++)
			used[first[y * 320 + x]] = true;
	for (int row = 0; row < kArrowSize; row++)
		for (int column = 0; column < kArrowSize; column++)
			used[*(const byte *)arrow->getBasePtr(column, row)] = true;
	int transparent = 2;
	while (transparent < 255 && used[transparent])
		transparent++;

	Common::Array<byte> cursor(width * height, transparent);
	for (int y = bounds.top; y < bounds.bottom; y++)
		for (int x = bounds.left; x < bounds.right; x++)
			if (first[y * 320 + x] == second[y * 320 + x])
				cursor[(layout.picture.y + y - bounds.top) * width + layout.picture.x + x - bounds.left] = first[y * 320 + x];
	if (onTarget)
		for (int row = 0; row < kArrowSize; row++)
			for (int column = 0; column < kArrowSize; column++) {
				const byte color = *(const byte *)arrow->getBasePtr(column, row);
				if (color != 0)
					cursor[(layout.arrow.y + row) * width + layout.arrow.x + column] = color;
			}
	CursorMan.replaceCursor(&cursor[0], width, height, onTarget ? layout.arrow.x : width / 2,
		onTarget ? layout.arrow.y : height / 2, transparent);
	_vm->_currCursorSprite = id;

	arrow->free();
	delete arrow;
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

static bool isTracedZone(const HotspotArea &traced, int kind, const Common::Rect &r) {
	return traced.kind == kind && traced.x1 == r.left && traced.y1 == r.top && traced.x2 == r.right && traced.y2 == r.bottom;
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
			if (h.shapeCount && h.module == _vm->_currentModuleNumber && h.scene == _vm->_currentSceneNumber &&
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

static bool isTracedItem(const HotspotItem &traced, const SceneItem &item) {
	return traced.itemIndex == item.itemIndex && traced.x == item.x && traced.y == item.y;
}

// An item or zone with traced shapes is pointed at by those, and by its own rectangle otherwise
const SceneItem *PointClick::findItem(int x, int y) const {
	const Common::Array<SceneItem> &items = _vm->_scene->getSceneItems();
	for (uint i = 0; i < items.size(); i++) {
		const SceneItem &item = items[i];
		if (!item.active)
			continue;
		const HotspotItem *traced = nullptr;
		for (uint j = 0; j < hotspotTables().items.size() && !traced; j++) {
			const HotspotItem &h = hotspotTables().items[j];
			if (h.shapeCount && h.module == _vm->_currentModuleNumber && h.scene == _vm->_currentSceneNumber &&
				isTracedItem(h, item))
				traced = &h;
		}
		const bool hit = traced ? shapesHit(traced->firstShape, traced->shapeCount, x, y) >= 0 :
			_vm->rectCompare(Common::Rect(x - 2, y - 2, x + 2, y + 2), Common::Rect(item.x - 8, item.y - 8, item.x + 8, item.y + 8));
		if (hit)
			return &item;
	}
	return nullptr;
}

const ScriptZone *PointClick::findZone(int x, int y, int kind, bool tracedOnly) const {
	const Scene *scene = _vm->_scene;
	const Common::Array<ScriptZone> &zones = scene->getScriptZones();
	const ScriptZone *found = nullptr;
	int foundArea = 0;
	for (uint i = 0; i < zones.size(); i++) {
		const ScriptZone &zone = zones[i];
		const Common::Rect &r = zone.rect;
		if (!scene->isZoneCurrent(zone) || (kind == kDoorKind ? !isDoorZone(zone) : zone.kind != kind))
			continue;
		// A door is pointed at by its traced shapes only, and no longer as the plain zone
		bool tracedDoor = false;
		for (uint j = 0; j < hotspotTables().areas.size() && !tracedDoor; j++)
			tracedDoor = hotspotTables().areas[j].shapeCount && hotspotTables().areas[j].kind == kDoorKind && hotspotTables().areas[j].module == _vm->_currentModuleNumber &&
				hotspotTables().areas[j].scene == _vm->_currentSceneNumber && isTracedZone(hotspotTables().areas[j], kDoorKind, r);
		if (kind == kDoorKind ? !tracedDoor : tracedDoor)
			continue;

		const HotspotArea *traced = nullptr;
		for (uint j = 0; j < hotspotTables().areas.size() && !traced; j++) {
			const HotspotArea &h = hotspotTables().areas[j];
			if (h.shapeCount && h.module == _vm->_currentModuleNumber && h.scene == _vm->_currentSceneNumber &&
				isTracedZone(h, kind, r))
				traced = &h;
		}

		if (tracedOnly && !traced)
			continue;

		int area;
		if (traced) {
			area = shapesHit(traced->firstShape, traced->shapeCount, x, y);
		} else {
			// The edges belong to the zone, as in the scripts' own test. A zone covering the whole room is no
			// place to point at, and would leave nowhere to simply walk
			const bool wholeRoom = r.width() >= 300 && r.height() >= 190;
			area = wholeRoom || x < r.left || x > r.right || y < r.top || y > r.bottom ? -1 :
				(r.right - r.left + 1) * (r.bottom - r.top + 1);
		}
		if (area >= 0 && (!found || area < foundArea)) {
			found = &zone;
			foundArea = area;
		}
	}
	return found;
}

void PointClick::getTracedHotspots(const CometEngine *vm, Common::Array<TracedHotspot> &hotspots) {
	const Scene *scene = vm->_scene;
	const Common::Array<ScriptZone> &zones = scene->getScriptZones();
	for (uint i = 0; i < hotspotTables().areas.size(); i++) {
		const HotspotArea &h = hotspotTables().areas[i];
		if (!h.shapeCount || h.module != vm->_currentModuleNumber || h.scene != vm->_currentSceneNumber)
			continue;
		bool active = false;
		for (uint j = 0; j < zones.size() && !active; j++)
			active = isTracedZone(h, h.kind == kDoorKind ? kDoorKind : zones[j].kind, zones[j].rect) && scene->isZoneCurrent(zones[j]) &&
				(h.kind != kDoorKind || isDoorZone(zones[j]));
		const TracedHotspot hotspot = { h.kind, -1, Common::Rect(h.x1, h.y1, h.x2, h.y2), active, h.firstShape, h.shapeCount };
		hotspots.push_back(hotspot);
	}

	for (uint i = 0; i < hotspotTables().exits.size(); i++) {
		const HotspotExit &h = hotspotTables().exits[i];
		if (!h.shapeCount || h.module != vm->_currentModuleNumber || h.scene != vm->_currentSceneNumber)
			continue;
		bool active = false;
		for (uint j = 0; j < scene->getExitCount() && !active; j++) {
			const SceneExitItem &exit = scene->getExit(j);
			active = h.direction == exit.directionIndex && h.toModule == exit.moduleNumber && h.toScene == exit.sceneNumber &&
				h.x1 == exit.x1 && h.x2 == exit.x2;
		}
		const TracedHotspot hotspot = { -2, h.toModule * 100 + h.toScene, Common::Rect(h.x1, 190, MAX<int>(h.x2, h.x1 + 1), 199), active, h.firstShape, h.shapeCount };
		hotspots.push_back(hotspot);
	}

	const Common::Array<SceneItem> &items = scene->getSceneItems();
	for (uint i = 0; i < hotspotTables().items.size(); i++) {
		const HotspotItem &h = hotspotTables().items[i];
		if (!h.shapeCount || h.module != vm->_currentModuleNumber || h.scene != vm->_currentSceneNumber)
			continue;
		bool active = false;
		for (uint j = 0; j < items.size() && !active; j++)
			active = items[j].active && isTracedItem(h, items[j]);
		const TracedHotspot hotspot = { -1, h.itemIndex, Common::Rect(h.x - 8, h.y - 8, h.x + 8, h.y + 8), active,
			h.firstShape, h.shapeCount };
		hotspots.push_back(hotspot);
	}
}

// A number at a point, moved right past the ones already there
static void drawHotspotNumber(Screen *screen, int number, int x, int y, Common::Array<Common::Rect> &taken) {
	const Common::String text = Common::String::format("%d", number);
	const int width = screen->getTextWidth((const byte *)text.c_str()) + 2;
	Common::Rect box(width, 9);
	box.moveTo(CLIP(x, 1, 319 - width), CLIP(y, 1, 190));
	for (uint i = 0; i < taken.size(); i++) {
		if (box.intersects(taken[i])) {
			box.moveTo(taken[i].right, box.top);
			if (box.right > 319)
				box.moveTo(1, box.top - 9);
			i = (uint)-1;
		}
	}
	taken.push_back(box);
	screen->drawTextOutlined(box.left, box.top, (const byte *)text.c_str(), 7, 0);
}

void PointClick::drawDebugHotspots(CometEngine *vm) {
	static const byte kColors[] = { 7, 172, 242, 19, 220, 21 };
	Screen *screen = vm->_screen;
	Common::Array<TracedHotspot> hotspots;
	getTracedHotspots(vm, hotspots);
	Common::Array<Common::Rect> taken;

	for (uint i = 0; i < hotspots.size(); i++) {
		const TracedHotspot &hotspot = hotspots[i];
		if (!hotspot.active)
			continue;
		const byte color = kColors[i % ARRAYSIZE(kColors)];
		const Common::Rect &target = hotspot.target;
		const int left = CLIP<int>(target.left, 0, 319), right = CLIP<int>(target.right, 0, 319);
		const int top = CLIP<int>(target.top, 0, 199), bottom = CLIP<int>(target.bottom, 0, 199);
		screen->frameRect(left, top, right, bottom, color);
		drawHotspotNumber(screen, i + 1, left + 2, top + 2, taken);

		for (int s = hotspot.firstShape; s < hotspot.firstShape + hotspot.shapeCount; s++) {
			const HotspotShape &shape = hotspotTables().shapes[s];
			const HotspotPoint *points = hotspotTables().points.begin() + shape.firstPoint;
			int sumX = 0, sumY = 0;
			for (int j = 0, k = shape.pointCount - 1; j < shape.pointCount; k = j++) {
				screen->drawLine(points[k].x, points[k].y, points[j].x, points[j].y, color);
				sumX += points[j].x;
				sumY += points[j].y;
			}
			const int x = sumX / shape.pointCount, y = sumY / shape.pointCount;
			// The line shows which zone a shape away from it belongs to
			screen->drawLine(x, y, CLIP(x, left, right), CLIP(y, top, bottom), color);
			drawHotspotNumber(screen, i + 1, x, y - 4, taken);
		}
	}
}

} // End of namespace Comet
