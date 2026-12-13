// SPDX-License-Identifier: MIT
// owui::Storage im Flash (NVS-Partition "appdata"). Schlüssel über 15 Zeichen werden gehasht.
#pragma once
#include "owui/platform.h"

namespace owui::esp {

class NvsStorage : public Storage {
public:
    bool Init();  // Partition öffnen (bei Formatfehler neu anlegen)
    std::string Get(std::string_view key, std::string_view fallback = {}) const override;
    void Set(std::string_view key, std::string_view value) override;

private:
    uint32_t handle_ = 0;
};

}  // namespace owui::esp
