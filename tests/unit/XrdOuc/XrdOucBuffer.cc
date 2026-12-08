#include "XrdOuc/XrdOucBuffer.hh"

#include <gtest/gtest.h>

TEST(XrdOucBuffPool, AllocatesAtSizeClassBoundaries)
{
  XrdOucBuffPool pool(1024, 3072);
  const struct { int requested; int allocated; } sizes[] = {
    {0, 1024}, {1, 1024}, {1024, 1024}, {1025, 2048},
    {2048, 2048}, {2049, 3072}, {3072, 3072}
  };
  for (const auto &size : sizes) {
    SCOPED_TRACE(size.requested);
    auto *buffer = pool.Alloc(size.requested);
    ASSERT_NE(buffer, nullptr);
    EXPECT_EQ(buffer->BuffSize(), size.allocated);
    buffer->Recycle();
  }
  EXPECT_EQ(pool.Alloc(pool.MaxSize() + 1), nullptr);
}
