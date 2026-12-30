/*
 * Copyright 2026 the Arx Libertatis 3DS port authors
 *
 * This file is part of Arx Libertatis.
 *
 * Arx Libertatis is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * Arx Libertatis is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with Arx Libertatis.  If not, see <http://www.gnu.org/licenses/>.
 */

#ifndef ARX_GAME_NOTESBOOK_H
#define ARX_GAME_NOTESBOOK_H

#include "game/GameTypes.h"
#include "script/Script.h"

class Entity;

bool isNotesBook(const Entity * entity);
bool notesBookUse(Entity & book);
bool notesBookStoreSheet(Entity & book, Entity & sheet);
ScriptResult notesBookCombine(Entity & source, Entity & target, bool peekOnly);
void notesBookStockShop(Entity & shop);
bool notesBookIsOpen();
void notesBookClose();
bool notesBookInput();
void notesBookDraw();

#endif // ARX_GAME_NOTESBOOK_H
