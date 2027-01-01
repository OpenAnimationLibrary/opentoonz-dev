#pragma once

namespace {
template <typename StyleSet>
bool canDrawInk(int incomingTone, int existingTone, int existingInk,
                bool selective, bool paletteOrder, const StyleSet &above) {
  if (!selective) return true;
  if (!paletteOrder) return existingTone != 0;
  // Lower tone means higher coverage. As in BluredBrush, palette order
  // breaks ties only. The caller already rejects weaker incoming ink.
  return incomingTone != existingTone || !above.contains(existingInk);
}
}  // namespace
