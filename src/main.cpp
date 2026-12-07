#include <Arduino.h>

#include "app/AppController.h"

static app::AppController g_app;

void setup() {
  g_app.begin();
}

void loop() {
  g_app.tick();
}
