#include "XrdSut/XrdSutBuckList.hh"

#include <memory>
#include <vector>

#include <gtest/gtest.h>

namespace {

// The list does not own the buckets, thus the fixture keeps them
class BuckListTest : public testing::Test {
protected:
  XrdSutBucket *NewBucket(int type)
  {
    buckets.push_back(std::make_unique<XrdSutBucket>(nullptr, 0, type));
    return buckets.back().get();
  }

  // The types of the buckets of the list, in the order of the iteration
  static std::vector<int> Types(XrdSutBuckList &list)
  {
    std::vector<int> types;
    for (XrdSutBucket *b = list.Begin(); b; b = list.Next())
      types.push_back(b->type);
    return types;
  }

  std::vector<std::unique_ptr<XrdSutBucket>> buckets;
};

} // namespace

TEST_F(BuckListTest, NewListIsEmpty)
{
  XrdSutBuckList list;
  EXPECT_EQ(list.Size(), 0);
  EXPECT_EQ(list.Begin(), nullptr);
  EXPECT_EQ(list.Next(), nullptr);
}

TEST_F(BuckListTest, EndOfEmptyListIsNull)
{
  XrdSutBuckList list;
  EXPECT_EQ(list.End(), nullptr);
}

TEST_F(BuckListTest, ConstructorWithBucketHasOneBucket)
{
  XrdSutBucket *b = NewBucket(1);
  XrdSutBuckList list(b);
  EXPECT_EQ(list.Size(), 1);
  EXPECT_EQ(list.Begin(), b);
  EXPECT_EQ(list.End(), b);
}

TEST_F(BuckListTest, PushBackAddsAtTheEnd)
{
  XrdSutBuckList list;
  list.PushBack(NewBucket(1));
  list.PushBack(NewBucket(2));
  list.PushBack(NewBucket(3));
  EXPECT_EQ(Types(list), (std::vector<int>{1, 2, 3}));
  const XrdSutBucket *last = list.End();
  ASSERT_NE(last, nullptr);
  EXPECT_EQ(last->type, 3);
}

TEST_F(BuckListTest, PutInFrontAddsAtTheBeginning)
{
  XrdSutBuckList list;
  list.PutInFront(NewBucket(1));
  list.PutInFront(NewBucket(2));
  list.PushBack(NewBucket(3));
  EXPECT_EQ(Types(list), (std::vector<int>{2, 1, 3}));
}

TEST_F(BuckListTest, IgnoresDuplicateBuckets)
{
  XrdSutBuckList list;
  XrdSutBucket *b = NewBucket(1);
  list.PushBack(b);
  list.PushBack(b);
  list.PutInFront(b);
  EXPECT_EQ(list.Size(), 1);
}

TEST_F(BuckListTest, RemoveOfFirstBucket)
{
  XrdSutBuckList list;
  XrdSutBucket *b = NewBucket(1);
  list.PushBack(b);
  list.PushBack(NewBucket(2));
  list.Remove(b);
  EXPECT_EQ(Types(list), (std::vector<int>{2}));
  EXPECT_EQ(list.Size(), 1);
}

TEST_F(BuckListTest, RemoveOfMiddleBucket)
{
  XrdSutBuckList list;
  list.PushBack(NewBucket(1));
  XrdSutBucket *b = NewBucket(2);
  list.PushBack(b);
  list.PushBack(NewBucket(3));
  list.Remove(b);
  EXPECT_EQ(Types(list), (std::vector<int>{1, 3}));
}

TEST_F(BuckListTest, RemoveOfUnknownBucketChangesNothing)
{
  XrdSutBuckList list;
  list.PushBack(NewBucket(1));
  list.Remove(NewBucket(2));
  EXPECT_EQ(Types(list), (std::vector<int>{1}));
}

TEST_F(BuckListTest, PushBackAfterRemoveOfLastBucket)
{
  XrdSutBuckList list;
  list.PushBack(NewBucket(1));
  XrdSutBucket *b = NewBucket(2);
  list.PushBack(b);
  list.Remove(b);
  list.PushBack(NewBucket(3));
  EXPECT_EQ(Types(list), (std::vector<int>{1, 3}));
  const XrdSutBucket *last = list.End();
  ASSERT_NE(last, nullptr);
  EXPECT_EQ(last->type, 3);
}

TEST_F(BuckListTest, PushBackAfterRemoveOfOnlyBucket)
{
  XrdSutBuckList list;
  XrdSutBucket *b = NewBucket(1);
  list.PushBack(b);
  list.Remove(b);
  EXPECT_EQ(list.End(), nullptr);
  list.PushBack(NewBucket(2));
  EXPECT_EQ(Types(list), (std::vector<int>{2}));
}

TEST_F(BuckListTest, RemoveOfTwoBucketsInSequence)
{
  XrdSutBuckList list;
  list.PushBack(NewBucket(1));
  XrdSutBucket *b2 = NewBucket(2);
  XrdSutBucket *b3 = NewBucket(3);
  list.PushBack(b2);
  list.PushBack(b3);
  list.PushBack(NewBucket(4));
  list.Remove(b2);
  list.Remove(b3);
  EXPECT_EQ(Types(list), (std::vector<int>{1, 4}));
}

TEST_F(BuckListTest, RemoveOfCurrentBucketAfterPutInFront)
{
  XrdSutBuckList list;
  XrdSutBucket *b1 = NewBucket(1);
  list.PushBack(b1);
  list.PushBack(NewBucket(2));
  list.Begin();
  list.PutInFront(NewBucket(3));
  list.Remove(b1);
  EXPECT_EQ(Types(list), (std::vector<int>{3, 2}));
  EXPECT_EQ(list.Size(), 2);
}

TEST_F(BuckListTest, RemoveDuringIterationKeepsOtherBuckets)
{
  XrdSutBuckList list;
  list.PushBack(NewBucket(1));
  list.PushBack(NewBucket(2));
  list.PushBack(NewBucket(3));

  for (XrdSutBucket *b = list.Begin(); b; b = list.Next()) {
    if (b->type == 1)
      list.Remove(b);
  }
  EXPECT_EQ(Types(list), (std::vector<int>{2, 3}));
}

// After a removal of the current bucket, Next() gives the bucket after it
TEST_F(BuckListTest, RemoveOfEachBucketDuringIterationVisitsAll)
{
  XrdSutBuckList list;
  list.PushBack(NewBucket(1));
  list.PushBack(NewBucket(2));
  list.PushBack(NewBucket(3));

  std::vector<int> visited;
  for (XrdSutBucket *b = list.Begin(); b; b = list.Next()) {
    visited.push_back(b->type);
    if (b->type < 3)
      list.Remove(b);
  }
  EXPECT_EQ(visited, (std::vector<int>{1, 2, 3}));
  EXPECT_EQ(Types(list), (std::vector<int>{3}));
}

TEST_F(BuckListTest, RemoveOfAllBucketsDuringIteration)
{
  XrdSutBuckList list;
  list.PushBack(NewBucket(1));
  list.PushBack(NewBucket(2));
  list.PushBack(NewBucket(3));

  std::vector<int> visited;
  for (XrdSutBucket *b = list.Begin(); b; b = list.Next()) {
    visited.push_back(b->type);
    list.Remove(b);
  }
  EXPECT_EQ(visited, (std::vector<int>{1, 2, 3}));
  EXPECT_EQ(list.Size(), 0);
  EXPECT_EQ(list.Begin(), nullptr);
  EXPECT_EQ(list.End(), nullptr);
}

// A removal of another bucket does not move the iteration
TEST_F(BuckListTest, RemoveOfAnotherBucketKeepsTheIteration)
{
  XrdSutBuckList list;
  XrdSutBucket *b1 = NewBucket(1);
  list.PushBack(b1);
  list.PushBack(NewBucket(2));
  XrdSutBucket *b3 = NewBucket(3);
  list.PushBack(b3);
  list.PushBack(NewBucket(4));

  std::vector<int> visited;
  for (XrdSutBucket *b = list.Begin(); b; b = list.Next()) {
    visited.push_back(b->type);
    if (b->type == 1)
      list.Remove(b3);
    if (b->type == 2)
      list.Remove(b1);
  }
  EXPECT_EQ(visited, (std::vector<int>{1, 2, 4}));
  EXPECT_EQ(Types(list), (std::vector<int>{2, 4}));
}
