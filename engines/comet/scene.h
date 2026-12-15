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

#ifndef COMET_SCENE_H
#define COMET_SCENE_H

#include "common/serializer.h"

#include "comet/comet.h"
#include "comet/resource.h"

namespace Comet {

struct SceneExitItem {
	int directionIndex;
	int moduleNumber;
	int sceneNumber;
	int x1, x2;
	void sync(Common::Serializer &s);
};

struct SceneItem {
	int itemIndex;
	bool active;
	int paramType;
	int x, y;
	void sync(Common::Serializer &s);
};

// A rectangle a script tests the hero against, kept for the debug view and point and click
struct ScriptZone {
	// kTrigger is a zone a script is waiting for the hero to step into
	enum Kind { kLook, kTalk, kOther, kTrigger };
	Kind kind;
	Common::Rect rect;
	int lastSeen;
};

class Scene {
public:
	Scene(CometEngine *vm);
	~Scene();
	void initBounds(byte *data);
	void initExits(byte *data);
	void getExitLink(int index, int &chapterNumber, int &sceneNumber);
	void addBlockingRect(int x1, int y1, int x2, int y2);
	void removeBlockingRect(int x, int y);
	uint16 checkCollisionWithBounds(const Common::Rect &collisionRect, int direction);
	uint16 checkCollisionWithExits(const Common::Rect &collisionRect, int direction);
	uint16 checkCollisionWithBlockingRects(Common::Rect &collisionRect, Common::Rect &obstacleRect);
	void getExitRect(int index, int &x1, int &y1, int &x2, int &y2) const;
	void findExitRect(int sceneNumber, int moduleNumber, int direction, int &x1, int &y1, int &x2, int &y2, int &outDirection);
	void addSceneItem(int itemIndex, int x, int y, int paramType);
	void removeSceneItem(int itemIndex);
	SceneItem *getSceneItemAt(const Common::Rect &rect);
	// The walk direction of the exit at or within the margin of a point, 0 if there is none
	int findExitAt(int x, int y, int margin) const;
	int findBoundsRight(int x, int y);
	int findBoundsLeft(int x, int y);
	void filterWalkDestXY(int &x, int &y, int deltaX, int deltaY);
	void superFilterWalkDestXY(int &x, int &y, int deltaX, int deltaY);
	void clear();
	void initBlockingRectsFromAnimation(AnimationResource *animation);
	void drawExits();
	void drawDebugWalkBoxes();
	void noteScriptZone(ScriptZone::Kind kind, const byte *args);
	// The scripts can also ask whether the hero talks while near a character
	// Which of the zones that act on their own, up to 32, a box overlaps, as a bit set
	uint32 getTriggersAt(const Common::Rect &box) const;
	void noteTalkActor(int actorIndex);
	bool isTalkActor(int actorIndex) const;
	// Which part of the screen each character covered when last drawn, empty if none. Called around its drawing
	void clearCharacterBounds();
	void beginCharacter();
	void endCharacter(int actorIndex);
	const Common::Rect &getCharacterBounds(int actorIndex) const { return _characterBounds[actorIndex]; }
	static const int kMaxCharacters = 16;
	const Common::Array<ScriptZone> &getScriptZones() const { return _scriptZones; }
	const Common::Array<SceneItem> &getSceneItems() const { return _sceneItems; }
	uint getExitCount() const { return _exits.size(); }
	const SceneExitItem &getExit(uint index) const { return _exits[index]; }
	void drawDebugZones();
	bool isZoneCurrent(const ScriptZone &zone) const;
	void loadOriginalTables(const byte *exitRows, int exitCount, const byte *rectRows, int rectCount, const byte *floorTable);
	void sync(Common::Serializer &s);
protected:
	CometEngine *_vm;
	Common::Array<Common::Rect> _blockingRects;
	Common::Array<SceneExitItem> _exits;
	Common::Array<SceneItem> _sceneItems;
	PointArray _bounds;
	byte _boundsMap[320];
	Common::Array<ScriptZone> _scriptZones;
	// When the scripts last tested each actor, -1 for never
	Common::Array<int> _talkActorSeen;
	Common::Rect _characterBounds[kMaxCharacters];
	Common::Array<byte> _screenBefore;
	void initBoundsMap();
	byte boundsAt(int x) const { return _boundsMap[CLIP<int>(x, 0, ARRAYSIZE(_boundsMap) - 1)]; }
	uint16 findSceneItemAt(const Common::Rect &rect);
	SceneItem *getSceneItem(int itemIndex);
	void syncExits(Common::Serializer &s);
	void syncSceneItems(Common::Serializer &s);
	void syncBounds(Common::Serializer &s);
	void syncBlockingRects(Common::Serializer &s);
	void syncBoundsMap(Common::Serializer &s);
};

} // End of namespace Comet

#endif
