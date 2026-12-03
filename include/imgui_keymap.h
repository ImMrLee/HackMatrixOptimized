#pragma once

#include "imgui/imgui.h"
#include <array>
#include <xkbcommon/xkbcommon.h>

// Maps an XKB keysym to the corresponding ImGuiKey.
// Returns ImGuiKey_None when the key has no ImGui equivalent.
inline ImGuiKey
keysymToImGuiKey(xkb_keysym_t sym)
{
  if (sym >= XKB_KEY_a && sym <= XKB_KEY_z) {
    return static_cast<ImGuiKey>(ImGuiKey_A + (sym - XKB_KEY_a));
  }
  if (sym >= XKB_KEY_A && sym <= XKB_KEY_Z) {
    return static_cast<ImGuiKey>(ImGuiKey_A + (sym - XKB_KEY_A));
  }
  if (sym >= XKB_KEY_0 && sym <= XKB_KEY_9) {
    return static_cast<ImGuiKey>(ImGuiKey_0 + (sym - XKB_KEY_0));
  }
  switch (sym) {
    case XKB_KEY_Return:
    case XKB_KEY_KP_Enter:
      return ImGuiKey_Enter;
    case XKB_KEY_Escape:
      return ImGuiKey_Escape;
    case XKB_KEY_BackSpace:
      return ImGuiKey_Backspace;
    case XKB_KEY_Tab:
      return ImGuiKey_Tab;
    case XKB_KEY_Delete:
      return ImGuiKey_Delete;
    case XKB_KEY_Home:
      return ImGuiKey_Home;
    case XKB_KEY_End:
      return ImGuiKey_End;
    case XKB_KEY_Left:
      return ImGuiKey_LeftArrow;
    case XKB_KEY_Right:
      return ImGuiKey_RightArrow;
    case XKB_KEY_Up:
      return ImGuiKey_UpArrow;
    case XKB_KEY_Down:
      return ImGuiKey_DownArrow;
    case XKB_KEY_space:
      return ImGuiKey_Space;
    case XKB_KEY_Shift_L:
      return ImGuiKey_LeftShift;
    case XKB_KEY_Shift_R:
      return ImGuiKey_RightShift;
    case XKB_KEY_Control_L:
      return ImGuiKey_LeftCtrl;
    case XKB_KEY_Control_R:
      return ImGuiKey_RightCtrl;
    case XKB_KEY_Alt_L:
      return ImGuiKey_LeftAlt;
    case XKB_KEY_Alt_R:
      return ImGuiKey_RightAlt;
    case XKB_KEY_Super_L:
      return ImGuiKey_LeftSuper;
    case XKB_KEY_Super_R:
      return ImGuiKey_RightSuper;
    default:
      return ImGuiKey_None;
  }
}

// ImGui's io.KeyCtrl/KeyShift/KeyAlt/KeySuper are derived from the reserved
// ImGuiMod_* keys, not from ImGuiKey_LeftCtrl/RightCtrl. Backends must send an
// additional AddKeyEvent() for the modifier flag; otherwise Ctrl/Shift
// shortcuts (Ctrl+Z, Shift snapping, Ctrl+click, ...) never fire.
inline ImGuiKeyChord
keysymToImGuiModifier(xkb_keysym_t sym)
{
  switch (sym) {
    case XKB_KEY_Control_L:
    case XKB_KEY_Control_R:
      return ImGuiMod_Ctrl;
    case XKB_KEY_Shift_L:
    case XKB_KEY_Shift_R:
      return ImGuiMod_Shift;
    case XKB_KEY_Alt_L:
    case XKB_KEY_Alt_R:
      return ImGuiMod_Alt;
    case XKB_KEY_Super_L:
    case XKB_KEY_Super_R:
      return ImGuiMod_Super;
    default:
      return 0;
  }
}

// 0 for the left key, 1 for the right key, -1 when this is not a modifier.
inline int
keysymToImGuiModifierSide(xkb_keysym_t sym)
{
  switch (sym) {
    case XKB_KEY_Control_L:
    case XKB_KEY_Shift_L:
    case XKB_KEY_Alt_L:
    case XKB_KEY_Super_L:
      return 0;
    case XKB_KEY_Control_R:
    case XKB_KEY_Shift_R:
    case XKB_KEY_Alt_R:
    case XKB_KEY_Super_R:
      return 1;
    default:
      return -1;
  }
}

// Tracks left/right modifier keys so releasing one side does not clear the
// modifier while the other side is still held.
struct ImGuiModifierTracker
{
  std::array<bool, 2> ctrl{};
  std::array<bool, 2> shift{};
  std::array<bool, 2> alt{};
  std::array<bool, 2> super{};

  bool update(xkb_keysym_t sym, bool pressed)
  {
    const ImGuiKeyChord modifier = keysymToImGuiModifier(sym);
    const int side = keysymToImGuiModifierSide(sym);
    if (modifier == 0 || side < 0) {
      return false;
    }
    sideState(modifier)[side] = pressed;
    return true;
  }

  bool down(ImGuiKeyChord modifier) const
  {
    const auto& sides = sideState(modifier);
    return sides[0] || sides[1];
  }

private:
  std::array<bool, 2>& sideState(ImGuiKeyChord modifier)
  {
    if (modifier == ImGuiMod_Ctrl) {
      return ctrl;
    }
    if (modifier == ImGuiMod_Shift) {
      return shift;
    }
    if (modifier == ImGuiMod_Alt) {
      return alt;
    }
    return super;
  }

  const std::array<bool, 2>& sideState(ImGuiKeyChord modifier) const
  {
    if (modifier == ImGuiMod_Ctrl) {
      return ctrl;
    }
    if (modifier == ImGuiMod_Shift) {
      return shift;
    }
    if (modifier == ImGuiMod_Alt) {
      return alt;
    }
    return super;
  }
};

// Feed one physical keysym to ImGui. Sends the real key plus the reserved
// ImGuiMod_* event so io.KeyCtrl/KeyShift/KeyAlt/KeySuper are updated.
inline void
forwardKeysymToImGui(ImGuiIO& io,
                     ImGuiModifierTracker& tracker,
                     xkb_keysym_t sym,
                     bool pressed)
{
  const ImGuiKey key = keysymToImGuiKey(sym);
  if (key != ImGuiKey_None) {
    io.AddKeyEvent(key, pressed);
  }
  const ImGuiKeyChord modifier = keysymToImGuiModifier(sym);
  if (modifier != 0 && tracker.update(sym, pressed)) {
    io.AddKeyEvent(static_cast<ImGuiKey>(modifier),
                   tracker.down(modifier));
  }
}
