/******************************************************************************/
/* Copyright (C) 2026, XRootD Collaboration                                  */
/*                                                                            */
/* This file is part of the XrdClHttp client plugin for XRootD.               */
/*                                                                            */
/* XRootD is free software: you can redistribute it and/or modify it under    */
/* the terms of the GNU Lesser General Public License as published by the     */
/* Free Software Foundation, either version 3 of the License, or (at your     */
/* option) any later version.                                                 */
/*                                                                            */
/* XRootD is distributed in the hope that it will be useful, but WITHOUT      */
/* ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or      */
/* FITNESS FOR A PARTICULAR PURPOSE.  See the GNU Lesser General Public       */
/* License for more details.                                                  */
/*                                                                            */
/* The copyright holder's institutional names and contributor's names may not */
/* be used to endorse or promote products derived from this software without  */
/* specific prior written permission of the institution or contributor.       */
/******************************************************************************/

#include "XrdClHttpWebDav.hh"
#include "XrdClHttpUtil.hh"

#include <tinyxml.h>

#include <charconv>
#include <cstring>

using namespace XrdClHttp;

bool
XrdClHttp::WebDavElementNameEquals(const TiXmlElement *element,
                                   const char *expected)
{
    if (!element || !element->Value()) return false;
    const char *name = element->Value();
    const char *separator = std::strrchr(name, ':');
    return !strcasecmp(separator ? separator + 1 : name, expected);
}

namespace {

TiXmlElement *SuccessfulProperties(TiXmlElement *propstat)
{
    if (!WebDavElementNameEquals(propstat, "propstat")) return nullptr;

    TiXmlElement *prop = nullptr;
    for (auto child = propstat->FirstChildElement(); child != nullptr;
         child = child->NextSiblingElement()) {
        if (WebDavElementNameEquals(child, "prop")) {
            prop = child;
        } else if (WebDavElementNameEquals(child, "status")) {
            const char *text = child->GetText();
            if (!text) return nullptr;
            auto value = trim_view(text);
            auto begin = value.find(' ');
            if (begin == std::string_view::npos) return nullptr;
            begin = value.find_first_not_of(' ', begin);
            if (begin == std::string_view::npos) return nullptr;
            auto code = value.substr(begin, value.find(' ', begin) - begin);
            if (code.size() != 3 || code[0] != '2' ||
                code.find_first_not_of("0123456789") != std::string_view::npos)
                return nullptr;
        }
    }
    return prop;
}

bool ReadProperties(TiXmlElement *prop, WebDavProperties &properties)
{
    for (auto child = prop->FirstChildElement(); child != nullptr;
         child = child->NextSiblingElement()) {
        if (WebDavElementNameEquals(child, "resourcetype")) {
            for (auto type = child->FirstChildElement(); type != nullptr;
                 type = type->NextSiblingElement()) {
                if (WebDavElementNameEquals(type, "collection")) {
                    properties.m_is_dir = true;
                    break;
                }
            }
        } else if (WebDavElementNameEquals(child, "getcontentlength")) {
            auto text = child->GetText();
            if (!text) continue;

            auto value = trim_view(text);
            if (value.empty()) continue;

            int64_t size = -1;
            auto result = std::from_chars(value.data(),
                                          value.data() + value.size(), size);
            if (result.ec != std::errc() ||
                result.ptr != value.data() + value.size() || size < 0) {
                return false;
            }
            properties.m_size = size;
        } else if (WebDavElementNameEquals(child, "getlastmodified")) {
            auto last_modified = child->GetText();
            if (!last_modified) return false;
            struct tm parsed_time{};
            if (!strptime(last_modified, "%a, %d %b %Y %H:%M:%S",
                          &parsed_time)) {
                return false;
            }
            properties.m_last_modified = timegm(&parsed_time);
        } else if (WebDavElementNameEquals(child, "href")) {
            // Only the response's direct href can name a directory entry.
            return false;
        } else if (WebDavElementNameEquals(child, "executable")) {
            auto executable = child->GetText();
            if (!executable) return false;
            properties.m_is_executable = !strcasecmp(executable, "T");
        }
    }

    return true;
}

}

bool
XrdClHttp::ParseWebDavResponseProperties(TiXmlElement *response,
                                         WebDavProperties &properties)
{
    if (!response) return false;

    // Servers may group the requested properties in separate propstats.
    // Validate the size only after the resource type and all groups are known.
    WebDavProperties parsed;
    for (auto group = response->FirstChildElement(); group != nullptr;
         group = group->NextSiblingElement()) {
        auto prop = SuccessfulProperties(group);
        if (prop && !ReadProperties(prop, parsed)) return false;
    }
    if (parsed.m_size < 0) {
        if (!parsed.m_is_dir) return false;
        parsed.m_size = 0;
    }
    properties = parsed;
    return true;
}

bool
XrdClHttp::ParseWebDavResponseQuota(TiXmlElement *response, WebDavQuota &quota)
{
    if (!response) return false;

    bool has_available = false;
    bool has_used = false;
    WebDavQuota parsed;
    for (auto group = response->FirstChildElement(); group != nullptr;
         group = group->NextSiblingElement()) {
        auto prop = SuccessfulProperties(group);
        if (!prop) continue;
        for (auto child = prop->FirstChildElement(); child != nullptr;
             child = child->NextSiblingElement()) {
            bool available = WebDavElementNameEquals(child, "quota-available-bytes");
            if (!available && !WebDavElementNameEquals(child, "quota-used-bytes"))
                continue;

            auto text = child->GetText();
            if (!text) return false;
            auto value = trim_view(text);
            auto &bytes = available ? parsed.m_available : parsed.m_used;
            auto end = value.data() + value.size();
            auto result = std::from_chars(value.data(), end, bytes);
            if (result.ec != std::errc() || result.ptr != end) return false;
            if (available) has_available = true;
            else has_used = true;
        }
    }
    if (!has_available || !has_used) return false;
    quota = parsed;
    return true;
}
