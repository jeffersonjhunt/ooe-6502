/**
 * @file device_registry.cpp
 * @brief The device types a machine file may name.
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 */

#include "device_registry.h"

#include <algorithm>
#include <fstream>

namespace ooe::emu
{
    std::string BuildContext::image_path(const std::string &image) const
    {
        if (image_dir.empty() || image.empty() || image == "-" || image[0] == '/')
            return image;
        const std::string beside = image_dir + "/" + image;
        return std::ifstream(beside, std::ios::binary) ? beside : image;
    }

    DeviceRegistry &DeviceRegistry::instance()
    {
        static DeviceRegistry *registry = [] {
            auto *r = new DeviceRegistry();
            register_builtin_devices(*r);
            return r;
        }();
        return *registry;
    }

    void DeviceRegistry::add(DeviceType type)
    {
        for (DeviceType &t : types_)
            if (t.keyword == type.keyword)
            {
                t = std::move(type);
                return;
            }
        types_.push_back(std::move(type));
    }

    void DeviceRegistry::add_finisher(std::function<std::string(BuildContext &)> step)
    {
        finishers_.push_back(std::move(step));
    }

    const DeviceType *DeviceRegistry::find(const std::string &keyword) const
    {
        for (const DeviceType &t : types_)
            if (t.keyword == keyword)
                return &t;
        return nullptr;
    }

    std::string DeviceRegistry::keyword_list(const std::string &first) const
    {
        std::string out = first;
        for (size_t i = 0; i < types_.size(); ++i)
            out += (out.empty() ? "" : i + 1 == types_.size() ? " or " : ", ") + types_[i].keyword;
        return out;
    }

    std::vector<std::string> DeviceRegistry::domains() const
    {
        std::vector<std::string> out;
        for (const DeviceType &t : types_)
            for (const auto &need : t.clocks)
                if (std::find(out.begin(), out.end(), need.first) == out.end())
                    out.push_back(need.first);
        return out;
    }

    std::string DeviceRegistry::foreign_option(const std::string &key) const
    {
        for (const DeviceType &t : types_)
            for (const auto &[k, why] : t.options)
                if (k == key)
                    return why;
        return {};
    }
} // namespace ooe::emu
