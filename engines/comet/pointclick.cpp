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
#include "comet/resource.h"
#include "comet/scene.h"
#include "comet/screen.h"
#include "comet/talktext.h"
#include "graphics/cursorman.h"

namespace Comet {

// Gives up on a walk that keeps bouncing off an obstacle
static const int kMaxWalkTicks = 200;
// or that no longer gets anywhere
static const int kStuckTicks = 30;
// How long to keep walking into an exit once there
static const int kMaxExitTicks = 40;
static const int kNoVerb = GuiCommandBar::kCBANone;
// The picture of a verb on the verb bar, without its frame: the verbs are 45 pixels apart
static const int kIconX = 15, kIconY = 11, kIconStep = 45, kIconWidth = 20, kIconHeight = 18;
// The cursor: the arrow, with the verb below and to the right of it
static const int kArrowSize = 16, kIconOffset = 10;
// Pictures from the icon sprite that are not on the verb bar: the walking figure of the map and "EXIT"
static const int kWalkCel = 26, kExitCel = 13;
// How close to an exit a click still counts, where nothing else is there
static const int kExitMargin = 10;

PointClick::PointClick(CometEngine *vm) : _vm(vm), _verb(kNoVerb), _cursorShown(false), _moduleNumber(-1), _sceneNumber(-1) {
	reset();
}

void PointClick::reset() {
	_goal = kGoalNone;
	_itemIndex = -1;
	_action = kNoVerb;
	_exitDirection = 0;
	_attempt = 0;
	_ticks = 0;
	_stuckTicks = 0;
}

int PointClick::update() {
	Common::Point click;
	const bool clicked = _vm->_input->takeClick(click);
	const bool rightClicked = _vm->_input->takeRightClick();
	Actor *hero = _vm->_actors->getActor(0);

	// Scene changes, text, menus and scripted movement end whatever was asked for
	if (_goal != kGoalNone && (_vm->_currentModuleNumber != _moduleNumber || _vm->_currentSceneNumber != _sceneNumber ||
		hero->_value6 == 4 || _vm->_input->getBlockedInput() == 0x0F))
		reset();

	if (!_vm->isKeyInputEnabled() || _vm->_input->getBlockedInput() == 0x0F) {
		if (_goal != kGoalNone && (hero->_walkStatus & 3))
			hero->stopWalking();
		reset();
		return 0;
	}

	if (rightClicked)
		nextVerb();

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
			hero->stopWalking();
			reset();
		}
		return 0;
	}

	// The walk has ended
	switch (_goal) {
	case kGoalItem: {
		const int direction = directionSeeingItem();
		if (direction)
			actOnItem(direction);
		else if (!walkNextToItem())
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
		if (isHeroInZone())
			arriveInZone();
		else if (!walkIntoZone())
			reset();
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
	SceneItem *item = findItem(mouseX, mouseY);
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

	reset();
	_clickPos = Common::Point(x, y);
	_moduleNumber = _vm->_currentModuleNumber;
	_sceneNumber = _vm->_currentSceneNumber;

	const Target target = findTarget(x, y);
	_action = target.action;

	if (target.item) {
		_goal = kGoalItem;
		_itemIndex = target.item->itemIndex;
		_itemPos = Common::Point(target.item->x, target.item->y);
		const int direction = directionSeeingItem();
		if (direction) {
			// Already within sight of it
			hero->stopWalking();
			actOnItem(direction);
		} else if (!walkNextToItem()) {
			reset();
		}
		return;
	}

	if (target.isZone) {
		_goal = kGoalZone;
		_zone = target.zone;
		// Looking and talking need no walk from inside the zone; a plain walk still goes where clicked
		if (_action != kNoVerb && isHeroInZone()) {
			hero->stopWalking();
			arriveInZone();
		} else if (!walkIntoZone()) {
			if (isHeroInZone())
				arriveInZone();
			else
				reset();
		}
		return;
	}

	_exitDirection = target.exitDirection;
	_goal = _exitDirection ? kGoalExit : kGoalWalk;
	if (!walkTo(x, y)) {
		// Already there: the next tick finishes the job
		_walkDest = Common::Point(hero->_x, hero->_y);
	}
}

PointClick::Target PointClick::findTarget(int x, int y) const {
	Target target;
	target.action = _verb;

	target.item = findItem(x, y);
	if (target.item) {
		if (_verb == kNoVerb)
			target.action = GuiCommandBar::kCBAVerbGet;
		target.icon = kIconGet;
		return target;
	}

	const Scene *scene = _vm->_scene;
	const ScriptZone *zone = nullptr;
	if (_verb == kNoVerb) {
		// An exit itself first, then the zones, then a near miss of an exit. A zone covering the whole
		// room is no place to point at, and would leave nowhere to simply walk
		target.exitDirection = scene->findExitAt(x, y, 0);
		if (!target.exitDirection) {
			// Where someone can be talked to and looked at, talking comes first
			if ((zone = scene->findScriptZoneAt(x, y, ScriptZone::kTalk, false))) {
				target.action = GuiCommandBar::kCBAVerbTalk;
				target.icon = kIconTalk;
			} else if ((zone = scene->findScriptZoneAt(x, y, ScriptZone::kLook, false))) {
				target.action = GuiCommandBar::kCBAVerbLook;
				target.icon = kIconLook;
			} else {
				target.exitDirection = scene->findExitAt(x, y, kExitMargin);
			}
		}
		if (target.exitDirection) {
			target.icon = kIconExit;
		} else if (!zone && (zone = scene->findScriptZoneAt(x, y, ScriptZone::kOther, false))) {
			target.icon = kIconWalk;
		}
	} else if (_verb == GuiCommandBar::kCBAVerbLook) {
		zone = scene->findScriptZoneAt(x, y, ScriptZone::kLook);
	} else if (_verb == GuiCommandBar::kCBAVerbTalk) {
		zone = scene->findScriptZoneAt(x, y, ScriptZone::kTalk);
	} else if (_verb == GuiCommandBar::kCBAUseItem) {
		// Using an item is tested as a place to stand in
		zone = scene->findScriptZoneAt(x, y, ScriptZone::kOther);
	}

	if (zone) {
		target.isZone = true;
		target.zone = zone->rect;
	}
	return target;
}

bool PointClick::isHeroInZone() const {
	return _vm->isPlayerInZone(_zone.left, _zone.top, _zone.right, _zone.bottom);
}

// Tries the clicked spot, then the middle, lower and upper part of the zone
bool PointClick::walkIntoZone() {
	const int centerX = (_zone.left + _zone.right) / 2, centerY = (_zone.top + _zone.bottom) / 2;
	const Common::Point spots[] = { _clickPos, Common::Point(centerX, centerY),
		Common::Point(centerX, _zone.bottom), Common::Point(centerX, _zone.top) };
	while (_attempt < ARRAYSIZE(spots)) {
		const Common::Point &spot = spots[_attempt++];
		if (walkTo(CLIP<int>(spot.x, 0, 319), CLIP<int>(spot.y, 0, 199)))
			return true;
	}
	return false;
}

void PointClick::arriveInZone() {
	if (_action != kNoVerb) {
		faceClick();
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
	if (!hero->startWalkToXY(x, y))
		return false;
	_walkDest = Common::Point(hero->_walkDestX, hero->_walkDestY);
	return true;
}

// Tries spots below, left and right of the item in turn
bool PointClick::walkNextToItem() {
	static const int kOffsets[][2] = { { 0, 30 }, { -35, 16 }, { 35, 16 }, { 0, 60 } };
	while (_attempt < ARRAYSIZE(kOffsets)) {
		const int *offset = kOffsets[_attempt++];
		if (walkTo(_itemPos.x + offset[0], CLIP(_itemPos.y + offset[1], 0, 199)))
			return true;
	}
	return false;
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

void PointClick::nextVerb() {
	static const int kVerbs[] = { kNoVerb, GuiCommandBar::kCBAVerbLook, GuiCommandBar::kCBAVerbGet,
		GuiCommandBar::kCBAVerbTalk, GuiCommandBar::kCBAUseItem };
	int index = 0;
	while (index < ARRAYSIZE(kVerbs) - 1 && kVerbs[index] != _verb)
		index++;
	index = (index + 1) % ARRAYSIZE(kVerbs);
	// There is nothing to use without a selected inventory item
	if (kVerbs[index] == GuiCommandBar::kCBAUseItem && _vm->_inventory.getSelectedItem() < 0)
		index = 0;
	// The Lovecraft Museum only has "look"
	if (_vm->getGameID() == GID_MUSEUM && index > 1)
		index = 0;
	_verb = kVerbs[index];
}

bool PointClick::setHoverCursor() {
	Icon icon = kIconNone;
	switch (_verb) {
	case GuiCommandBar::kCBAVerbTalk:
		icon = kIconTalk;
		break;
	case GuiCommandBar::kCBAVerbGet:
		icon = kIconGet;
		break;
	case GuiCommandBar::kCBAUseItem:
		icon = kIconUse;
		break;
	case GuiCommandBar::kCBAVerbLook:
		icon = kIconLook;
		break;
	default:
		if (_vm->isKeyInputEnabled())
			icon = findTarget(_vm->_input->getMouseX(), _vm->_input->getMouseY()).icon;
		break;
	}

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

// The arrow with a picture below and to the right of it
void PointClick::showCursor(Icon icon) {
	// Stands in for the sprite data pointer by which the engine knows what the cursor shows
	static const byte kCursorIds[kIconCount] = {};
	if (_vm->_currCursorSprite == &kCursorIds[icon])
		return;

	Graphics::Surface *picture;
	if (icon == kIconWalk || icon == kIconExit) {
		const AnimationCel *cel = _vm->_iconSprite->getCel(icon == kIconWalk ? kWalkCel : kExitCel);
		picture = decompressAnimationCel(cel->getData(), cel->getWidth(), cel->getHeight());
	} else {
		// Draw the verb as the verb bar does and cut it out; the screen is put back afterwards
		static const int kIconVerbs[] = { 0, GuiCommandBar::kCBAVerbTalk, GuiCommandBar::kCBAVerbGet,
			GuiCommandBar::kCBAUseItem, GuiCommandBar::kCBAVerbLook };
		const int verb = kIconVerbs[icon];
		byte *saved = new byte[64000];
		byte *drawn = new byte[64000];
		_vm->_screen->copyToScreen(saved);
		_vm->_screen->fillRect(0, 0, 319, 199, 0);
		_vm->_screen->drawAnimationElement(_vm->_iconSprite, 0, 0, 0);
		_vm->_screen->drawAnimationElement(_vm->_iconSprite, verb + 1, 0, 0);
		_vm->_screen->copyToScreen(drawn);
		_vm->_screen->copyFromScreen(saved);

		picture = new Graphics::Surface();
		picture->create(kIconWidth, kIconHeight, Graphics::PixelFormat::createFormatCLUT8());
		for (int row = 0; row < kIconHeight; row++)
			memcpy(picture->getBasePtr(0, row), drawn + (kIconY + row) * 320 + kIconX + verb * kIconStep, kIconWidth);
		delete[] saved;
		delete[] drawn;
	}

	Graphics::Surface *arrow = _vm->_systemMouseCursor->createSurface();
	const int width = MAX<int>(kArrowSize, kIconOffset + picture->w);
	const int height = MAX<int>(kArrowSize, kIconOffset + picture->h);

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

	Common::Array<byte> cursor(width * height, transparent);
	// A sprite's colour 0 is see-through; the verb bar's pictures are opaque
	const bool isSprite = icon == kIconWalk || icon == kIconExit;
	for (int row = 0; row < picture->h; row++)
		for (int column = 0; column < picture->w; column++) {
			const byte color = *(const byte *)picture->getBasePtr(column, row);
			if (color != 0 || !isSprite)
				cursor[(kIconOffset + row) * width + kIconOffset + column] = color;
		}
	// The arrow goes on top
	for (int row = 0; row < kArrowSize; row++)
		for (int column = 0; column < kArrowSize; column++) {
			const byte color = *(const byte *)arrow->getBasePtr(column, row);
			if (color != 0)
				cursor[row * width + column] = color;
		}
	CursorMan.replaceCursor(&cursor[0], width, height, 0, 0, transparent);
	_vm->_currCursorSprite = &kCursorIds[icon];

	picture->free();
	delete picture;
	arrow->free();
	delete arrow;
}

SceneItem *PointClick::findItem(int x, int y) const {
	return _vm->_scene->getSceneItemAt(Common::Rect(x - 2, y - 2, x + 2, y + 2));
}

} // End of namespace Comet
