#pragma once

#include "common/types.h"
#include "common/util.h"

#include <string>

namespace focus {

class ConfigStore {
public:
    explicit ConfigStore(std::wstring data_dir);

    AppConfig load() const;
    bool save(const AppConfig& cfg) const;
    std::wstring config_path() const;

    static AppConfig make_default_config();
    static Json config_to_json(const AppConfig& cfg);
    static AppConfig config_from_json(const Json& j);
    static Json status_to_json(const FocusStatus& st);

private:
    std::wstring data_dir_;
};

} // namespace focus
