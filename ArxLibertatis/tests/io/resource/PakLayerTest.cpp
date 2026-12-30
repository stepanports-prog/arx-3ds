/*
 * Copyright 2026 Arx Libertatis Team (see the AUTHORS file)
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

#include "io/resource/PakLayerTest.h"

#include <string>

#include "io/fs/FilePath.h"
#include "io/fs/Filesystem.h"
#include "io/fs/FileStream.h"
#include "io/resource/PakReader.h"

CPPUNIT_TEST_SUITE_REGISTRATION(PakLayerTest);

namespace {

void writeFile(const fs::path & path, const char * contents) {
	CPPUNIT_ASSERT(fs::create_directories(path.parent()));
	fs::ofstream file(path, fs::fstream::out | fs::fstream::binary | fs::fstream::trunc);
	file << contents;
	CPPUNIT_ASSERT(file.good());
}

} // anonymous namespace

void PakLayerTest::removeLayerTest() {
	
	const fs::path root = "paklayertest";
	writeFile(root / "base" / "script.asl", "original");
	writeFile(root / "first" / "script.asl", "first");
	writeFile(root / "first" / "new" / "item.asl", "added");
	writeFile(root / "second" / "script.asl", "second");
	
	PakReader reader;
	CPPUNIT_ASSERT(reader.addFiles(root / "base", "graph"));
	CPPUNIT_ASSERT(!reader.hasLayer());
	
	// Two directories overriding the same file, and mounting again after removal
	for(int i = 0; i < 2; i++) {
		
		CPPUNIT_ASSERT(reader.addLayerFiles(root / "first", "graph"));
		CPPUNIT_ASSERT(reader.addLayerFiles(root / "second", "graph"));
		CPPUNIT_ASSERT(reader.hasLayer());
		CPPUNIT_ASSERT_EQUAL(std::string("second"), reader.read("graph/script.asl"));
		CPPUNIT_ASSERT_EQUAL(std::string("added"), reader.read("graph/new/item.asl"));
		
		reader.removeLayer();
		CPPUNIT_ASSERT(!reader.hasLayer());
		CPPUNIT_ASSERT_EQUAL(std::string("original"), reader.read("graph/script.asl"));
		CPPUNIT_ASSERT(!reader.hasFile("graph/new/item.asl"));
		CPPUNIT_ASSERT(!reader.getDirectory("graph/new"));
		CPPUNIT_ASSERT(reader.getDirectory("graph"));
		
	}
	
	reader.clear();
	CPPUNIT_ASSERT(fs::remove_all(root));
	
}
