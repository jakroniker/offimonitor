#pragma once

#include "core/Types.h"

namespace app {

class ConfigStore {
 public:
  static void load(core::AppConfig& cfg);
  static bool save(const core::AppConfig& cfg);
  static bool factoryReset();
};

}  // namespace app
