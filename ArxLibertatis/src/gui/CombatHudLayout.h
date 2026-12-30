// Copyright 2026 Arx Libertatis 3DS port authors. GPL-3.0-or-later.
#ifndef ARX_GUI_COMBATHUDLAYOUT_H
#define ARX_GUI_COMBATHUDLAYOUT_H
#include <algorithm>
#include <cstddef>
namespace combatHud {
struct Layout {
	float left, right, split, rowTop, rowBottom, activeTop, activeBottom, mapBottom, aimBottom;
};
inline Layout layout(float width, float height, float scale, float healthRight, float manaLeft) {
	const float left = std::max(8.f * scale, healthRight + 12.f * scale);
	const float right = std::min(width - 8.f * scale, manaLeft - 12.f * scale);
	return {left, right, width * .5f + 96.f * scale, height - 192.f * scale,
	        height - 100.f * scale, height - 98.f * scale, height - 18.f * scale,
	        height - 248.f * scale, height - 132.f * scale};
}
inline float preparedScale(float normal) { return std::max(normal, 64.f / 24.f); }
inline float mapZoom(bool combat) { return combat ? 2.f : 1.f; }
struct Cell { float left, top, edge; };
struct EffectGrid {
	float edge, gap;
	std::size_t columns;
	Cell atRight(std::size_t index, float right, float bottom) const {
		return {right - edge - float(index % columns) * (edge + gap),
		        bottom - edge - float(index / columns) * (edge + gap), edge};
	}
	Cell at(std::size_t index, float left, float bottom) const {
		return {left + float(index % columns) * (edge + gap),
		        bottom - edge - float(index / columns) * (edge + gap), edge};
	}
};
inline EffectGrid effectGrid(std::size_t count, float width, float height, float edge, float gap) {
	edge = std::min(edge, std::max(1.f, width));
	std::size_t columns = 1;
	for(int attempt = 0; attempt < 32; ++attempt) {
		columns = std::max<std::size_t>(1, std::size_t(std::max(0.f, width + gap) / (edge + gap)));
		const std::size_t rows = (count + columns - 1) / columns;
		if(rows == 0 || float(rows) * (edge + gap) - gap <= height) break;
		edge *= .85f;
		gap *= .85f;
	}
	return {edge, gap, columns};
}
inline bool spellsVisible(bool dual, bool combat, bool /*inventory*/, bool book, bool note, bool drawing) {
	return !dual || (!book && !note && (combat || !drawing));
}
}
#endif
