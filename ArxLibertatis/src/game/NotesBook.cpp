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

#include "game/NotesBook.h"

#include <algorithm>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "core/Core.h"
#include "core/PortGameplay.h"
#include "game/Entity.h"
#include "game/EntityManager.h"
#include "game/Inventory.h"
#include "game/Item.h"
#include "graphics/Draw.h"
#include "graphics/font/Font.h"
#include "gui/Cursor.h"
#include "gui/Interface.h"
#include "gui/Note.h"
#include "gui/Text.h"
#include "input/Input.h"
#include "core/Localisation.h"
#include "scene/GameSound.h"
#include "scene/Interactive.h"
#include "script/ScriptEvent.h"

static EntityHandle g_readingBook;
static size_t g_readingSheet = 0;

bool isNotesBook(const Entity * entity) {
	return portGameplay() && entity && entity->className() == "notes_book";
}

static bool isSheet(const Entity & item) {
	// Ordinary notes and the quest forms, deeds and flyers keep their original entities and scripts.
	const std::string_view name = item.className();
	return name == "note" || name == "note2" || name == "notice" || name == "blank_form"
	       || name == "signed_form" || name == "deed_chicken";
}

static std::vector<EntityHandle> sheets(const Entity & book) {
	std::vector<EntityHandle> result;
	if(book.inventory) {
		for(auto slot : book.inventory->slotsInGrid()) {
			if(slot.entity && slot.show) {
				result.push_back(slot.entity->index());
			}
		}
	}
	return result;
}

bool notesBookIsOpen() {
	return g_note.isOpen() && isNotesBook(entities.get(g_readingBook));
}

void notesBookClose() {
	g_readingBook = EntityHandle();
}

static void showSheet(Entity & book, size_t index) {
	const auto pages = sheets(book);
	std::string text;
	if(!pages.empty()) {
		index = std::min(index, pages.size() - 1);
		// Reading has the same quest effects as using the original sheet.
		ARX_INTERFACE_NoteClose();
		SendIOScriptEvent(entities.player(), entities.get(pages[index]), SM_INVENTORYUSE);
		if(g_note.isOpen()) {
			text = g_note.text();
		}
	}
	if(text.empty()) {
		text = getLocalised("system_3ds_notes_book_empty");
	}
	if(!g_note.isOpen()) {
		ARX_INTERFACE_NoteOpen(Note::Book, "system_3ds_notes_book_empty");
	}
	// Reuse the original book background and pagination; no flattening or destruction of the quest item.
	g_note.setData(Note::Book, text);
	g_note.setPage(0);
	g_readingBook = book.index();
	g_readingSheet = index;
}

bool notesBookUse(Entity & book) {
	if(!isNotesBook(&book)) {
		return false;
	}
	showSheet(book, 0);
	return true;
}

bool notesBookStoreSheet(Entity & book, Entity & sheet) {
	if(!isNotesBook(&book) || !isSheet(sheet)) return false;
	if(!book.inventory) book.inventory = std::make_unique<Inventory>(&book, Vec2s(20, 20));
	if(!book.inventory->insert(&sheet)) return false;
	ARX_SOUND_PlayInterface(g_snd.BOOK_PAGE_TURN);
	return true;
}

ScriptResult notesBookCombine(Entity & source, Entity & target, bool peekOnly) {
	Entity * book = isNotesBook(&source) ? &source : (isNotesBook(&target) ? &target : nullptr);
	if(!book) {
		return REFUSE;
	}
	Entity & other = book == &source ? target : source;
	if(isSheet(other)) {
		if(peekOnly) {
			return DESTRUCTIVE;
		}
		notesBookStoreSheet(*book, other);
		return ACCEPT;
	}
	if(book != &source) {
		return ACCEPT;
	}
	// Like the key ring, try the original quest items against the target. A quest may consume a sheet.
	const auto stored = sheets(*book);
	const EntityHandle targetHandle = target.index();
	for(EntityHandle handle : stored) {
		Entity * sheet = entities.get(handle);
		if(!sheet) {
			continue;
		}
		ScriptParameters parameters(sheet->idString());
		parameters.setPeekOnly(peekOnly);
		ScriptResult result = SendIOScriptEvent(sheet, &target, SM_COMBINE, parameters);
		if(result == DESTRUCTIVE || entities.get(targetHandle) != &target) {
			return result;
		}
	}
	return ACCEPT;
}

void notesBookStockShop(Entity & shop) {
	// Alicia's provisions shop, whose INIT supplies the key ring. Also works in already visited levels/saves.
	if(!portGameplay() || shop.idString() != "chest_metal_0029" || !shop.inventory
	   || GETVarValueLong(shop.m_variables, "\xA7" "notes_book_stocked")) {
		return;
	}
	Entity * book = AddItem("graph/obj3d/interactive/items/provisions/notes_book/notes_book");
	if(book) {
		SendInitScriptEvent(book);
		book->scriptload = 1;
		if(shop.inventory->insert(book)) {
			SETVarValueLong(shop.m_variables, "\xA7" "notes_book_stocked", 1);
		} else {
			book->destroy(); // retry next opening if the shop was full
		}
	}
}

static Rectf sheetButton(bool next) {
	return Rectf(Vec2f(g_note.area().center().x + (next ? -28.f : -72.f), g_note.area().bottom - 38.f), 40.f, 32.f);
}

static void turnSheet(int direction) {
	Entity * book = entities.get(g_readingBook);
	if(!book) {
		return;
	}
	if(direction > 0 && g_note.page() + 2 < g_note.pageCount()) {
		g_note.setPage(g_note.page() + 2);
	} else if(direction < 0 && g_note.page() > 0) {
		g_note.setPage(g_note.page() - 2);
	} else {
		const auto pages = sheets(*book);
		if(pages.empty()) {
			return;
		}
		const int next = std::clamp(int(g_readingSheet) + direction, 0, int(pages.size()) - 1);
		if(next == int(g_readingSheet)) {
			return;
		}
		showSheet(*book, size_t(next));
		if(direction < 0 && g_note.pageCount() > 0) {
			g_note.setPage((g_note.pageCount() - 1) / 2 * 2);
		}
	}
	ARX_SOUND_PlayInterface(g_snd.BOOK_PAGE_TURN);
}

bool notesBookInput() {
	if(!notesBookIsOpen()) {
		return false;
	}
	const MenuNavigation & nav = GInput->cursorNavigation();
	if(nav.back || nav.accept) {
		ARX_INTERFACE_NoteClose();
		return true;
	}
	if(nav.up || nav.left) {
		turnSheet(-1);
	} else if(nav.down || nav.right) {
		turnSheet(1);
	}
	for(bool next : { false, true }) {
		if(sheetButton(next).contains(Vec2f(uiMouse()))) {
			cursorSetInteraction();
			if(eeMouseUp1()) {
				turnSheet(next ? 1 : -1);
			}
			return true;
		}
	}
	return false;
}

void notesBookDraw() {
	if(!notesBookIsOpen()) {
		return;
	}
	for(bool next : { false, true }) {
		const Rectf rect = sheetButton(next);
		EERIEDrawBitmap(rect, 0.f, nullptr, Color::gray(0.2f));
		hFontInGame->draw(Vec2i(rect.topLeft() + Vec2f(12.f, 2.f)), next ? "v" : "^", Color::white);
	}
	const Entity * book = entities.get(g_readingBook);
	std::string label = std::to_string(sheets(*book).empty() ? 0 : g_readingSheet + 1) + " / " + std::to_string(sheets(*book).size());
	hFontInGame->draw(Vec2i(g_note.area().center().x + 20.f, g_note.area().bottom - 34.f), label, Color::black);
}
