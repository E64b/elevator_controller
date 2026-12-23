#include "main.h"

void autoMode() {
  if (key.keyMode) {
    if (data.autoMode && data.keyIsPressed) {
      data.autoMode = false;
      key.keyUp = false;
      key.keyDown = false;
    } else if (key.keyUp && !data.autoMode) {
      data.autoMode = true;
      data.keyIsPressed = false;
    } else if (key.keyDown && !data.autoMode) {
      data.autoMode = true;
      data.keyIsPressed = false;
    }
  }
}
