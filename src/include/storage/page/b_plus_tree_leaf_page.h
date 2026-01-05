//===----------------------------------------------------------------------===//
//
//                         BusTub
//
// b_plus_tree_leaf_page.h
//
// Identification: src/include/storage/page/b_plus_tree_leaf_page.h
//
// Copyright (c) 2015-2025, Carnegie Mellon University Database Group
//
//===----------------------------------------------------------------------===//

#pragma once

#include <iostream>
#include <string>
#include <utility>
#include <vector>

#include "storage/page/b_plus_tree_page.h"

namespace bustub {

#define B_PLUS_TREE_LEAF_PAGE_TYPE BPlusTreeLeafPage<KeyType, ValueType, KeyComparator, NumTombs>
#define LEAF_PAGE_HEADER_SIZE 16
#define LEAF_PAGE_DEFAULT_TOMB_CNT 0
#define LEAF_PAGE_TOMB_CNT ((NumTombs < 0) ? LEAF_PAGE_DEFAULT_TOMB_CNT : NumTombs)
#define LEAF_PAGE_SLOT_CNT                                                                               \
  ((BUSTUB_PAGE_SIZE - LEAF_PAGE_HEADER_SIZE - sizeof(size_t) - (LEAF_PAGE_TOMB_CNT * sizeof(size_t))) / \
   (sizeof(KeyType) + sizeof(ValueType)))  // NOLINT

/**
 * Store indexed key and record id(record id = page id combined with slot id,
 * see include/common/rid.h for detailed implementation) together within leaf
 * page. Only support unique key.
 *
 * Leaf pages also contain a fixed buffer of "tombstone" indexes for entries
 * that have been deleted.
 *
 * Leaf page format (keys are stored in order, tomb order is up to you):
 *  --------------------
 * | HEADER | TOMB_SIZE | (where TOMB_SIZE is num_tombstones_)
 *  --------------------
 *  -----------------------------------
 * | TOMB(0) | TOMB(1) | ... | TOMB(k) |
 *  -----------------------------------
 *  ---------------------------------
 * | KEY(1) | KEY(2) | ... | KEY(n) |
 *  ---------------------------------
 *  ---------------------------------
 * | RID(1) | RID(2) | ... | RID(n) |
 *  ---------------------------------
 *
 *  Header format (size in byte, 16 bytes in total):
 *  -----------------------------------------------
 * | PageType (4) | CurrentSize (4) | MaxSize (4) |
 *  -----------------------------------------------
 *  -----------------
 * | NextPageId (4) |
 *  -----------------
 */
FULL_INDEX_TEMPLATE_ARGUMENTS_DEFN
class BPlusTreeLeafPage : public BPlusTreePage {
 public:
  // Delete all constructor / destructor to ensure memory safety
  BPlusTreeLeafPage() = delete;
  BPlusTreeLeafPage(const BPlusTreeLeafPage &other) = delete;

  void Init(int max_size = LEAF_PAGE_SLOT_CNT);

  auto GetTombstones() const -> std::vector<KeyType>;

  // Helper methods
  auto GetNextPageId() const -> page_id_t;
  void SetNextPageId(page_id_t next_page_id);
  auto KeyAt(int index) const -> KeyType;

  /**
   * @brief for test only return a string representing all keys in
   * this leaf page formatted as "(tombkey1, tombkey2, ...|key1,key2,key3,...)"
   *
   * @return std::string
   */
  auto ToString() const -> std::string {
    std::string kstr = "(";
    bool first = true;

    auto tombs = GetTombstones();
    for (size_t i = 0; i < tombs.size(); i++) {
      kstr.append(std::to_string(tombs[i].ToString()));
      if ((i + 1) < tombs.size()) {
        kstr.append(",");
      }
    }

    kstr.append("|");

    for (int i = 0; i < GetSize(); i++) {
      KeyType key = KeyAt(i);
      if (first) {
        first = false;
      } else {
        kstr.append(",");
      }

      kstr.append(std::to_string(key.ToString()));
    }
    kstr.append(")");

    return kstr;
  }

 private:
  page_id_t next_page_id_;
  size_t num_tombstones_;
  // Fixed-size tombstone buffer (indexes into key_array_ / rid_array_).
  size_t tombstones_[LEAF_PAGE_TOMB_CNT];
  // Array members for page data.
  KeyType key_array_[LEAF_PAGE_SLOT_CNT];
  ValueType rid_array_[LEAF_PAGE_SLOT_CNT];
  // (Spring 2025) Feel free to add more fields and helper functions below if needed

 public:
  // Helper method to get value at specified index
  auto ValueAt(int index) const -> ValueType { return rid_array_[index]; }

  // Helper method to set key at specified index
  void SetKeyAt(int index, const KeyType &key) { key_array_[index] = key; }

  // Helper method to set value at specified index
  void SetValueAt(int index, const ValueType &value) { rid_array_[index] = value; }

  // Get number of tombstones
  auto GetNumTombstones() const -> size_t { return num_tombstones_; }

  // Check if an index has a tombstone
  auto HasTombstone(int index) const -> bool {
    for (size_t i = 0; i < num_tombstones_; i++) {
      if (static_cast<int>(tombstones_[i]) == index) {
        return true;
      }
    }
    return false;
  }

  // Add a tombstone for the given index
  void AddTombstone(int index) {
    std::cerr << "AddTombstone: LEAF_PAGE_TOMB_CNT=" << LEAF_PAGE_TOMB_CNT 
              << ", num_tombstones_=" << num_tombstones_ << ", this=" << reinterpret_cast<const void*>(this) 
              << ", offset_of_num_tombs=" << (reinterpret_cast<const char*>(&num_tombstones_) - reinterpret_cast<const char*>(this))
              << ", sizeof_class=" << sizeof(*this) << std::endl;
    if (LEAF_PAGE_TOMB_CNT > 0 && num_tombstones_ < static_cast<size_t>(LEAF_PAGE_TOMB_CNT)) {
      tombstones_[num_tombstones_++] = static_cast<size_t>(index);
    }
  }

  // Check if tombstone buffer is full
  auto IsTombstoneFull() const -> bool {
    return LEAF_PAGE_TOMB_CNT > 0 && num_tombstones_ >= static_cast<size_t>(LEAF_PAGE_TOMB_CNT);
  }

  // Pop the oldest tombstone and return its index
  auto PopOldestTombstone() -> int {
    if (num_tombstones_ == 0) {
      return -1;
    }
    int oldest = static_cast<int>(tombstones_[0]);
    // Shift all tombstones left
    for (size_t i = 0; i < num_tombstones_ - 1; i++) {
      tombstones_[i] = tombstones_[i + 1];
    }
    num_tombstones_--;
    return oldest;
  }

  // Remove a specific tombstone by the index it points to
  void RemoveTombstone(int entry_index) {
    size_t new_count = 0;
    for (size_t i = 0; i < num_tombstones_; i++) {
      if (static_cast<int>(tombstones_[i]) != entry_index) {
        tombstones_[new_count++] = tombstones_[i];
      }
    }
    num_tombstones_ = new_count;
  }

  // Clear all tombstones
  void ClearTombstones() { num_tombstones_ = 0; }

  // Update tombstone indices after physical deletion at given index
  void UpdateTombstonesAfterDelete(int deleted_index) {
    size_t new_count = 0;
    for (size_t i = 0; i < num_tombstones_; i++) {
      if (static_cast<int>(tombstones_[i]) == deleted_index) {
        // This tombstone is being physically deleted, skip it
        continue;
      }
      if (static_cast<int>(tombstones_[i]) > deleted_index) {
        // Shift index down
        tombstones_[new_count++] = tombstones_[i] - 1;
      } else {
        tombstones_[new_count++] = tombstones_[i];
      }
    }
    num_tombstones_ = new_count;
  }

  // Set tombstones array directly (used for redistribution/merge)
  void SetTombstones(const size_t *tombs, size_t count) {
    num_tombstones_ = count;
    for (size_t i = 0; i < count && i < static_cast<size_t>(LEAF_PAGE_TOMB_CNT); i++) {
      tombstones_[i] = tombs[i];
    }
  }

  // Get tombstone at index
  auto GetTombstoneAt(size_t i) const -> size_t { return tombstones_[i]; }
};

}  // namespace bustub
