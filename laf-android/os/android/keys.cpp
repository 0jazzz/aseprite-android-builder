// LAF Android backend
// Copyright (C) 2026  Aseprite Android Builder contributors
//
// This file is released under the terms of the MIT license.
// Read LICENSE.txt for more information.

#ifdef HAVE_CONFIG_H
  #include "config.h"
#endif

#include "os/android/keys.h"

namespace os {

KeyScancode android_keycode_to_scancode(int32_t keycode)
{
  switch (keycode) {
    case AKEYCODE_A: return kKeyA;
    case AKEYCODE_B: return kKeyB;
    case AKEYCODE_C: return kKeyC;
    case AKEYCODE_D: return kKeyD;
    case AKEYCODE_E: return kKeyE;
    case AKEYCODE_F: return kKeyF;
    case AKEYCODE_G: return kKeyG;
    case AKEYCODE_H: return kKeyH;
    case AKEYCODE_I: return kKeyI;
    case AKEYCODE_J: return kKeyJ;
    case AKEYCODE_K: return kKeyK;
    case AKEYCODE_L: return kKeyL;
    case AKEYCODE_M: return kKeyM;
    case AKEYCODE_N: return kKeyN;
    case AKEYCODE_O: return kKeyO;
    case AKEYCODE_P: return kKeyP;
    case AKEYCODE_Q: return kKeyQ;
    case AKEYCODE_R: return kKeyR;
    case AKEYCODE_S: return kKeyS;
    case AKEYCODE_T: return kKeyT;
    case AKEYCODE_U: return kKeyU;
    case AKEYCODE_V: return kKeyV;
    case AKEYCODE_W: return kKeyW;
    case AKEYCODE_X: return kKeyX;
    case AKEYCODE_Y: return kKeyY;
    case AKEYCODE_Z: return kKeyZ;
    case AKEYCODE_0: return kKey0;
    case AKEYCODE_1: return kKey1;
    case AKEYCODE_2: return kKey2;
    case AKEYCODE_3: return kKey3;
    case AKEYCODE_4: return kKey4;
    case AKEYCODE_5: return kKey5;
    case AKEYCODE_6: return kKey6;
    case AKEYCODE_7: return kKey7;
    case AKEYCODE_8: return kKey8;
    case AKEYCODE_9: return kKey9;
    case AKEYCODE_NUMPAD_0: return kKey0Pad;
    case AKEYCODE_NUMPAD_1: return kKey1Pad;
    case AKEYCODE_NUMPAD_2: return kKey2Pad;
    case AKEYCODE_NUMPAD_3: return kKey3Pad;
    case AKEYCODE_NUMPAD_4: return kKey4Pad;
    case AKEYCODE_NUMPAD_5: return kKey5Pad;
    case AKEYCODE_NUMPAD_6: return kKey6Pad;
    case AKEYCODE_NUMPAD_7: return kKey7Pad;
    case AKEYCODE_NUMPAD_8: return kKey8Pad;
    case AKEYCODE_NUMPAD_9: return kKey9Pad;
    case AKEYCODE_NUMPAD_DIVIDE: return kKeySlashPad;
    case AKEYCODE_NUMPAD_MULTIPLY: return kKeyAsterisk;
    case AKEYCODE_NUMPAD_SUBTRACT: return kKeyMinusPad;
    case AKEYCODE_NUMPAD_ADD: return kKeyPlusPad;
    case AKEYCODE_NUMPAD_DOT: return kKeyStop;
    case AKEYCODE_NUMPAD_ENTER: return kKeyEnterPad;
    case AKEYCODE_F1: return kKeyF1;
    case AKEYCODE_F2: return kKeyF2;
    case AKEYCODE_F3: return kKeyF3;
    case AKEYCODE_F4: return kKeyF4;
    case AKEYCODE_F5: return kKeyF5;
    case AKEYCODE_F6: return kKeyF6;
    case AKEYCODE_F7: return kKeyF7;
    case AKEYCODE_F8: return kKeyF8;
    case AKEYCODE_F9: return kKeyF9;
    case AKEYCODE_F10: return kKeyF10;
    case AKEYCODE_F11: return kKeyF11;
    case AKEYCODE_F12: return kKeyF12;
    case AKEYCODE_ESCAPE: return kKeyEsc;
    case AKEYCODE_BACK: return kKeyEsc;
    case AKEYCODE_GRAVE: return kKeyBackquote;
    case AKEYCODE_MINUS: return kKeyMinus;
    case AKEYCODE_EQUALS: return kKeyEquals;
    case AKEYCODE_DEL: return kKeyBackspace;
    case AKEYCODE_TAB: return kKeyTab;
    case AKEYCODE_LEFT_BRACKET: return kKeyOpenbrace;
    case AKEYCODE_RIGHT_BRACKET: return kKeyClosebrace;
    case AKEYCODE_ENTER: return kKeyEnter;
    case AKEYCODE_SEMICOLON: return kKeySemicolon;
    case AKEYCODE_APOSTROPHE: return kKeyQuote;
    case AKEYCODE_BACKSLASH: return kKeyBackslash;
    case AKEYCODE_COMMA: return kKeyComma;
    case AKEYCODE_PERIOD: return kKeyStop;
    case AKEYCODE_SLASH: return kKeySlash;
    case AKEYCODE_SPACE: return kKeySpace;
    case AKEYCODE_INSERT: return kKeyInsert;
    case AKEYCODE_FORWARD_DEL: return kKeyDel;
    case AKEYCODE_MOVE_HOME: return kKeyHome;
    case AKEYCODE_MOVE_END: return kKeyEnd;
    case AKEYCODE_PAGE_UP: return kKeyPageUp;
    case AKEYCODE_PAGE_DOWN: return kKeyPageDown;
    case AKEYCODE_DPAD_LEFT: return kKeyLeft;
    case AKEYCODE_DPAD_RIGHT: return kKeyRight;
    case AKEYCODE_DPAD_UP: return kKeyUp;
    case AKEYCODE_DPAD_DOWN: return kKeyDown;
    case AKEYCODE_SYSRQ: return kKeyPrtscr;
    case AKEYCODE_SCROLL_LOCK: return kKeyScrLock;
    case AKEYCODE_NUM_LOCK: return kKeyNumLock;
    case AKEYCODE_CAPS_LOCK: return kKeyCapsLock;
    case AKEYCODE_BREAK: return kKeyPause;
    case AKEYCODE_SHIFT_LEFT: return kKeyLShift;
    case AKEYCODE_SHIFT_RIGHT: return kKeyRShift;
    case AKEYCODE_CTRL_LEFT: return kKeyLControl;
    case AKEYCODE_CTRL_RIGHT: return kKeyRControl;
    case AKEYCODE_ALT_LEFT: return kKeyAlt;
    case AKEYCODE_ALT_RIGHT: return kKeyAltGr;
    case AKEYCODE_META_LEFT: return kKeyLWin;
    case AKEYCODE_META_RIGHT: return kKeyRWin;
    default: return kKeyNil;
  }
}

KeyModifiers android_meta_to_modifiers(int32_t metaState)
{
  KeyModifiers modifiers = kKeyNoneModifier;
  if (metaState & AMETA_SHIFT_ON)
    modifiers |= kKeyShiftModifier;
  if (metaState & AMETA_CTRL_ON)
    modifiers |= kKeyCtrlModifier;
  if (metaState & AMETA_ALT_ON)
    modifiers |= kKeyAltModifier;
  if (metaState & AMETA_META_ON)
    modifiers |= kKeyWinModifier;
  return modifiers;
}

int32_t android_keycode_to_unicode(int32_t keycode, int32_t metaState)
{
  const bool shift = (metaState & AMETA_SHIFT_ON) != 0;
  const bool caps = (metaState & AMETA_CAPS_LOCK_ON) != 0;

  if (keycode >= AKEYCODE_A && keycode <= AKEYCODE_Z) {
    const int32_t letter = 'a' + (keycode - AKEYCODE_A);
    return (shift ^ caps) ? (letter - 'a' + 'A') : letter;
  }
  if (keycode >= AKEYCODE_0 && keycode <= AKEYCODE_9) {
    if (!shift)
      return '0' + (keycode - AKEYCODE_0);
    static const char shifted[] = ")!@#$%^&*(";
    return shifted[keycode - AKEYCODE_0];
  }

  switch (keycode) {
    case AKEYCODE_SPACE: return ' ';
    case AKEYCODE_GRAVE: return shift ? '~' : '`';
    case AKEYCODE_MINUS: return shift ? '_' : '-';
    case AKEYCODE_EQUALS: return shift ? '+' : '=';
    case AKEYCODE_LEFT_BRACKET: return shift ? '{' : '[';
    case AKEYCODE_RIGHT_BRACKET: return shift ? '}' : ']';
    case AKEYCODE_BACKSLASH: return shift ? '|' : '\\';
    case AKEYCODE_SEMICOLON: return shift ? ':' : ';';
    case AKEYCODE_APOSTROPHE: return shift ? '"' : '\'';
    case AKEYCODE_COMMA: return shift ? '<' : ',';
    case AKEYCODE_PERIOD: return shift ? '>' : '.';
    case AKEYCODE_SLASH: return shift ? '?' : '/';
    case AKEYCODE_TAB: return '\t';
    case AKEYCODE_NUMPAD_0: return '0';
    case AKEYCODE_NUMPAD_1: return '1';
    case AKEYCODE_NUMPAD_2: return '2';
    case AKEYCODE_NUMPAD_3: return '3';
    case AKEYCODE_NUMPAD_4: return '4';
    case AKEYCODE_NUMPAD_5: return '5';
    case AKEYCODE_NUMPAD_6: return '6';
    case AKEYCODE_NUMPAD_7: return '7';
    case AKEYCODE_NUMPAD_8: return '8';
    case AKEYCODE_NUMPAD_9: return '9';
    case AKEYCODE_NUMPAD_DIVIDE: return '/';
    case AKEYCODE_NUMPAD_MULTIPLY: return '*';
    case AKEYCODE_NUMPAD_SUBTRACT: return '-';
    case AKEYCODE_NUMPAD_ADD: return '+';
    case AKEYCODE_NUMPAD_DOT: return '.';
    default: return 0;
  }
}

} // namespace os
