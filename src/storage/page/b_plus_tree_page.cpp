//===----------------------------------------------------------------------===//
//
//                         BusTub
//
// b_plus_tree_page.cpp
//
// Identification: src/storage/page/b_plus_tree_page.cpp
//
// Copyright (c) 2015-2025, Carnegie Mellon University Database Group
//
//===----------------------------------------------------------------------===//

#include "storage/page/b_plus_tree_page.h"

namespace bustub {

/*
 * Helper methods to get/set page type
 * Page type enum class is defined in b_plus_tree_page.h
 */
auto BPlusTreePage::IsLeafPage() const -> bool { return page_type_ == IndexPageType::LEAF_PAGE; }
void BPlusTreePage::SetPageType(IndexPageType page_type) { page_type_ = page_type; }

/*
 * Helper methods to get/set size (number of key/value pairs stored in that
 * page)
 */
auto BPlusTreePage::GetSize() const -> int { return size_; }
void BPlusTreePage::SetSize(int size) { size_ = size; }
void BPlusTreePage::ChangeSizeBy(int amount) { size_ += amount; }

/*
 * Helper methods to get/set max size (capacity) of the page
 */
auto BPlusTreePage::GetMaxSize() const -> int { return max_size_; }
void BPlusTreePage::SetMaxSize(int size) { max_size_ = size; }

/*
 * Helper method to get min page size
 * Generally, min page size == max page size / 2
 * For leaf page: ceil(max_size / 2)
 * For internal page: ceil((max_size + 1) / 2) - 1 = floor(max_size / 2)
 * Note: Internal page stores n keys and n+1 pointers, but size represents key count
 */
auto BPlusTreePage::GetMinSize() const -> int {
  if (IsLeafPage()) {
    // Leaf page: at least ceil(max_size / 2) entries
    return (max_size_ + 1) / 2;
  }
  // Internal page: at least ceil((max_size + 1) / 2) children
  // which means at least ceil((max_size + 1) / 2) - 1 keys
  // But since size represents the number of key-value pairs (including invalid first key)
  // we need at least 2 children, so at least 2 entries
  return (max_size_ + 1) / 2;
}

}  // namespace bustub
