//------------------------------------------------------------------------------
// Tests for the loader of the crypto factories, see
// src/XrdCrypto/XrdCryptoFactory.cc
//------------------------------------------------------------------------------

#include <gtest/gtest.h>

#include <string>

#include "XrdCrypto/XrdCryptoFactory.hh"

// The gsi and pwd servers get the name of the factory from the client
TEST(CryptoFactoryTest, GetCryptoFactoryLoadsTheSslFactory)
{
   XrdCryptoFactory *factory = XrdCryptoFactory::GetCryptoFactory("ssl");
   ASSERT_NE(factory, nullptr);
   EXPECT_STREQ(factory->Name(), "ssl");
}

TEST(CryptoFactoryTest, GetCryptoFactoryRefusesALongName)
{
   EXPECT_EQ(XrdCryptoFactory::GetCryptoFactory(std::string(200, 'a').c_str()), nullptr);
}

// A name has at most 9 characters, so that it fits in MAXFACTORYNAMELEN
TEST(CryptoFactoryTest, GetCryptoFactoryRefusesANameOfTenCharacters)
{
   EXPECT_EQ(XrdCryptoFactory::GetCryptoFactory("abcdefghij"), nullptr);
}

TEST(CryptoFactoryTest, GetCryptoFactoryRefusesANameWithAPath)
{
   EXPECT_EQ(XrdCryptoFactory::GetCryptoFactory("../ssl"), nullptr);
}
