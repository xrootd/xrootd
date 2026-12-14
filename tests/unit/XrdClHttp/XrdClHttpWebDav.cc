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

#include "XrdClHttp/XrdClHttpWebDav.hh"

#include <gtest/gtest.h>
#include <tinyxml.h>

namespace {

bool ParseResponseProperties(const char *xml,
                             XrdClHttp::WebDavProperties &properties)
{
    TiXmlDocument document;
    document.Parse(xml);
    return !document.Error() && XrdClHttp::ParseWebDavResponseProperties(
        document.RootElement(), properties);
}

bool ParseProperties(const char *xml, XrdClHttp::WebDavProperties &properties)
{
    const std::string response = std::string("<response><propstat>") +
        xml + "</propstat></response>";
    return ParseResponseProperties(response.c_str(), properties);
}

bool ParseResponseQuota(const char *xml, XrdClHttp::WebDavQuota &quota)
{
    TiXmlDocument document;
    document.Parse(xml);
    return !document.Error() && XrdClHttp::ParseWebDavResponseQuota(
        document.RootElement(), quota);
}

}

TEST(WebDavParserTest, MatchesLocalNamesWithArbitraryPrefixes)
{
    TiXmlDocument document;
    document.Parse("<ns0:collection xmlns:ns0=\"DAV:\"/>");

    EXPECT_TRUE(XrdClHttp::WebDavElementNameEquals(
        document.RootElement(), "collection"));
    EXPECT_FALSE(XrdClHttp::WebDavElementNameEquals(
        document.RootElement(), "resourcetype"));
}

TEST(WebDavParserTest, AllowsDirectoryWithEmptyContentLength)
{
    XrdClHttp::WebDavProperties properties;
    ASSERT_TRUE(ParseProperties(
        "<d:prop xmlns:d=\"DAV:\">"
        "<d:getcontentlength/>"
        "<d:resourcetype><d:collection/></d:resourcetype>"
        "</d:prop>", properties));

    EXPECT_TRUE(properties.m_is_dir);
    EXPECT_EQ(properties.m_size, 0);
}

TEST(WebDavParserTest, RequiresContentLengthForRegularResources)
{
    XrdClHttp::WebDavProperties missing;
    EXPECT_FALSE(ParseProperties(
        "<d:prop xmlns:d=\"DAV:\"><d:resourcetype/></d:prop>", missing));

    XrdClHttp::WebDavProperties empty;
    EXPECT_FALSE(ParseProperties(
        "<d:prop xmlns:d=\"DAV:\"><d:getcontentlength/></d:prop>", empty));
}

TEST(WebDavParserTest, ParsesValidRegularResourceSize)
{
    XrdClHttp::WebDavProperties properties;
    ASSERT_TRUE(ParseProperties(
        "<d:prop xmlns:d=\"DAV:\">"
        "<d:getcontentlength> 123 </d:getcontentlength>"
        "<d:resourcetype/>"
        "</d:prop>", properties));

    EXPECT_FALSE(properties.m_is_dir);
    EXPECT_EQ(properties.m_size, 123);
}

TEST(WebDavParserTest, RejectsInvalidContentLength)
{
    for (auto value : {"-1", "12 bytes", "9223372036854775808"}) {
        XrdClHttp::WebDavProperties properties;
        std::string xml = "<d:prop xmlns:d=\"DAV:\"><d:getcontentlength>";
        xml += value;
        xml += "</d:getcontentlength></d:prop>";
        EXPECT_FALSE(ParseProperties(xml.c_str(), properties)) << value;
    }
}

TEST(WebDavParserTest, UsesTheSuccessfulPropstatAfterAnUnsuccessfulOne)
{
    XrdClHttp::WebDavProperties properties;
    ASSERT_TRUE(ParseResponseProperties(
        "<d:response xmlns:d=\"DAV:\">"
        "<d:propstat>"
        "<d:status>HTTP/1.1 404 Not Found</d:status><d:prop/>"
        "</d:propstat>"
        "<d:propstat>"
        "<d:status>HTTP/1.1 200 OK</d:status>"
        "<d:prop><d:getcontentlength>123</d:getcontentlength></d:prop>"
        "</d:propstat>"
        "</d:response>", properties));

    EXPECT_EQ(properties.m_size, 123);
}

TEST(WebDavParserTest, RejectsPropertiesWithAWhitespaceOnlyStatus)
{
    XrdClHttp::WebDavProperties properties;
    EXPECT_FALSE(ParseResponseProperties(
        "<d:response xmlns:d=\"DAV:\"><d:propstat>"
        "<d:status>   </d:status>"
        "<d:prop><d:getcontentlength>123</d:getcontentlength></d:prop>"
        "</d:propstat></d:response>", properties));
}

TEST(WebDavParserTest, RejectsAnHrefInsideProperties)
{
    XrdClHttp::WebDavProperties properties;
    EXPECT_FALSE(ParseResponseProperties(
        "<d:response xmlns:d=\"DAV:\"><d:href>/dir/file</d:href>"
        "<d:propstat><d:prop><d:getcontentlength>123</d:getcontentlength>"
        "<d:href>/dir/other</d:href></d:prop>"
        "<d:status>HTTP/1.1 200 OK</d:status></d:propstat>"
        "</d:response>", properties));
}

TEST(WebDavParserTest, RequiresSuccessfulPropstatEntry)
{
    XrdClHttp::WebDavProperties properties;
    EXPECT_FALSE(ParseResponseProperties(
        "<d:response xmlns:d=\"DAV:\">"
        "<d:propstat>"
        "<d:status>HTTP/1.1 404 Not Found</d:status><d:prop/>"
        "</d:propstat>"
        "</d:response>", properties));
}

TEST(WebDavParserTest, CombinesSuccessfulPropertyGroups)
{
    XrdClHttp::WebDavProperties properties;
    ASSERT_TRUE(ParseResponseProperties(
        "<d:response xmlns:d=\"DAV:\">"
        "<d:propstat><d:prop><d:executable>T</d:executable></d:prop>"
        "<d:status>HTTP/1.1 200 OK</d:status></d:propstat>"
        "<d:propstat><d:prop><d:getcontentlength>123</d:getcontentlength>"
        "</d:prop><d:status>HTTP/1.1 200 OK</d:status></d:propstat>"
        "<d:propstat><d:prop><d:executable>F</d:executable></d:prop>"
        "<d:status>HTTP/1.1 404 Not Found</d:status></d:propstat>"
        "</d:response>", properties));

    EXPECT_TRUE(properties.m_is_executable);
    EXPECT_EQ(properties.m_size, 123);
}

TEST(WebDavParserTest, ParsesQuotaWithArbitraryPrefix)
{
    XrdClHttp::WebDavQuota quota;
    ASSERT_TRUE(ParseResponseQuota(
        "<x:response xmlns:x=\"DAV:\"><x:propstat>"
        "<x:status>HTTP/1.1 200 OK</x:status><x:prop>"
        "<x:quota-used-bytes>17</x:quota-used-bytes>"
        "<x:quota-available-bytes>83</x:quota-available-bytes>"
        "</x:prop></x:propstat></x:response>", quota));
    EXPECT_EQ(quota.m_used, 17);
    EXPECT_EQ(quota.m_available, 83);
}

TEST(WebDavParserTest, RequiresBothQuotaProperties)
{
    XrdClHttp::WebDavQuota quota;
    EXPECT_FALSE(ParseResponseQuota(
        "<d:response xmlns:d=\"DAV:\"><d:propstat>"
        "<d:status>HTTP/1.1 200 OK</d:status><d:prop>"
        "<d:quota-used-bytes>17</d:quota-used-bytes>"
        "</d:prop></d:propstat></d:response>", quota));
}

TEST(WebDavParserTest, CombinesQuotaGroupsAndIgnoresUnrelatedProperties)
{
    XrdClHttp::WebDavQuota quota;
    ASSERT_TRUE(ParseResponseQuota(
        "<d:response xmlns:d=\"DAV:\">"
        "<d:propstat><d:prop><d:displayname>data</d:displayname>"
        "<d:quota-used-bytes>17</d:quota-used-bytes></d:prop>"
        "<d:status>HTTP/1.1 200 OK</d:status></d:propstat>"
        "<d:propstat><d:prop><d:quota-available-bytes>83</d:quota-available-bytes>"
        "</d:prop><d:status>HTTP/1.1 200 OK</d:status></d:propstat>"
        "</d:response>", quota));

    EXPECT_EQ(quota.m_used, 17);
    EXPECT_EQ(quota.m_available, 83);
}

TEST(WebDavParserTest, RejectsInvalidQuotaValues)
{
    XrdClHttp::WebDavQuota quota;
    EXPECT_FALSE(ParseResponseQuota(
        "<d:response xmlns:d=\"DAV:\"><d:propstat>"
        "<d:status>HTTP/1.1 200 OK</d:status><d:prop>"
        "<d:quota-used-bytes>17</d:quota-used-bytes>"
        "<d:quota-available-bytes>83 bytes</d:quota-available-bytes>"
        "</d:prop></d:propstat></d:response>", quota));
}
