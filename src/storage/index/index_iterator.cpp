//===----------------------------------------------------------------------===//
//
//                         BusTub
//
// index_iterator.cpp
//
// Identification: src/storage/index/index_iterator.cpp
//
// Copyright (c) 2015-2025, Carnegie Mellon University Database Group
//
//===----------------------------------------------------------------------===//

/**
 * index_iterator.cpp
 */
#include <cassert>

#include "storage/index/index_iterator.h"

namespace bustub {

/**
 * @note you can change the destructor/constructor method here
 * set your own input parameters
 */
FULL_INDEX_TEMPLATE_ARGUMENTS
INDEXITERATOR_TYPE::IndexIterator() = default;

FULL_INDEX_TEMPLATE_ARGUMENTS
INDEXITERATOR_TYPE::IndexIterator(TracedBufferPoolManager *bpm, page_id_t page_id, int index)
    : bpm_(bpm), page_id_(page_id), index_(index) {
  // Advance to first valid entry if current is tombstoned
  if (page_id_ != INVALID_PAGE_ID) {
    AdvanceToNextValid();
    UpdateCache();
  }
}

FULL_INDEX_TEMPLATE_ARGUMENTS
INDEXITERATOR_TYPE::~IndexIterator() = default;  // NOLINT

FULL_INDEX_TEMPLATE_ARGUMENTS
auto INDEXITERATOR_TYPE::IsEnd() -> bool { return page_id_ == INVALID_PAGE_ID; }

FULL_INDEX_TEMPLATE_ARGUMENTS
auto INDEXITERATOR_TYPE::operator*() -> std::pair<const KeyType &, const ValueType &> {
  return {current_key_, current_value_};
}

FULL_INDEX_TEMPLATE_ARGUMENTS
auto INDEXITERATOR_TYPE::operator++() -> INDEXITERATOR_TYPE & {
  if (page_id_ == INVALID_PAGE_ID) {
    return *this;
  }

  ReadPageGuard guard = bpm_->ReadPage(page_id_);
  auto leaf_page = guard.As<LeafPage>();

  index_++;

  // Check if we need to move to next leaf
  if (index_ >= leaf_page->GetSize()) {
    page_id_ = leaf_page->GetNextPageId();
    index_ = 0;
    guard.Drop();

    if (page_id_ != INVALID_PAGE_ID) {
      AdvanceToNextValid();
    }
  } else {
    guard.Drop();
    AdvanceToNextValid();
  }

  UpdateCache();
  return *this;
}

FULL_INDEX_TEMPLATE_ARGUMENTS
void INDEXITERATOR_TYPE::AdvanceToNextValid() {
  while (page_id_ != INVALID_PAGE_ID) {
    ReadPageGuard guard = bpm_->ReadPage(page_id_);
    auto leaf_page = guard.As<LeafPage>();

    // Find next non-tombstoned entry
    while (index_ < leaf_page->GetSize() && leaf_page->HasTombstone(index_)) {
      index_++;
    }

    if (index_ < leaf_page->GetSize()) {
      // Found valid entry
      return;
    }

    // Move to next leaf
    page_id_ = leaf_page->GetNextPageId();
    index_ = 0;
  }
}

FULL_INDEX_TEMPLATE_ARGUMENTS
void INDEXITERATOR_TYPE::UpdateCache() {
  if (page_id_ != INVALID_PAGE_ID) {
    ReadPageGuard guard = bpm_->ReadPage(page_id_);
    auto leaf_page = guard.As<LeafPage>();
    current_key_ = leaf_page->KeyAt(index_);
    current_value_ = leaf_page->ValueAt(index_);
  }
}

template class IndexIterator<GenericKey<4>, RID, GenericComparator<4>>;

template class IndexIterator<GenericKey<8>, RID, GenericComparator<8>>;
template class IndexIterator<GenericKey<8>, RID, GenericComparator<8>, 3>;
template class IndexIterator<GenericKey<8>, RID, GenericComparator<8>, 2>;
template class IndexIterator<GenericKey<8>, RID, GenericComparator<8>, 1>;
template class IndexIterator<GenericKey<8>, RID, GenericComparator<8>, -1>;

template class IndexIterator<GenericKey<16>, RID, GenericComparator<16>>;

template class IndexIterator<GenericKey<32>, RID, GenericComparator<32>>;

template class IndexIterator<GenericKey<64>, RID, GenericComparator<64>>;

}  // namespace bustub
