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

#ifndef ARX_UTIL_ALIGNEDCOPY_H
#define ARX_UTIL_ALIGNEDCOPY_H

#include <cstddef>
#include <cstring>
#include <type_traits>


namespace util {

/*!
 * Aligned copy of a packed file format structure stored at an arbitrary offset in a byte buffer.
 *
 * File format structures are declared under #pragma pack(1) and records of variable size
 * (strings, script variables) mean that they are not necessarily aligned in the buffer.
 * Accessing their fields in place is only safe as long as the compiler remembers the packing:
 * once a reference or pointer to a field escapes (const T & parameters such as in std::min or
 * std::chrono::duration, conversion operators of nested structures, ...) the compiler may use
 * instructions that require natural alignment (VFP loads, ldrd, ldm on ARM) and fault.
 *
 * Packed types have an alignment of 1, so plain locals of that type are not guaranteed to be
 * aligned either - this wrapper places the structure at an address suitable for any scalar type.
 * Fields at offsets that are a multiple of their size are then naturally aligned in memory.
 *
 * The buffer itself is only accessed using std::memcpy.
 */
template <typename T>
class AlignedCopy {
	
	static_assert(std::is_trivially_copyable_v<T>, "file format structures must be trivially copyable");
	static_assert(std::is_trivially_default_constructible_v<T>, "file format structures must be trivial");
	
	alignas(alignof(std::max_align_t)) T m_value;
	
public:
	
	//! Zero-initialized structure
	AlignedCopy() noexcept : m_value() {
		static_assert(alignof(AlignedCopy) == alignof(std::max_align_t), "must not be packed");
	}
	
	//! Copy the structure from data + pos and advance pos past it
	AlignedCopy(const char * data, size_t & pos) noexcept {
		static_assert(alignof(AlignedCopy) == alignof(std::max_align_t), "must not be packed");
		std::memcpy(static_cast<void *>(&m_value), data + pos, sizeof(T));
		pos += sizeof(T);
	}
	
	//! Copy the structure to data + pos and advance pos past it
	void store(char * data, size_t & pos) const noexcept {
		std::memcpy(data + pos, static_cast<const void *>(&m_value), sizeof(T));
		pos += sizeof(T);
	}
	
	[[nodiscard]] T * get() noexcept { return &m_value; }
	[[nodiscard]] const T * get() const noexcept { return &m_value; }
	
	[[nodiscard]] T & operator*() noexcept { return m_value; }
	[[nodiscard]] const T & operator*() const noexcept { return m_value; }
	
	[[nodiscard]] T * operator->() noexcept { return &m_value; }
	[[nodiscard]] const T * operator->() const noexcept { return &m_value; }
	
};

} // namespace util

#endif // ARX_UTIL_ALIGNEDCOPY_H
