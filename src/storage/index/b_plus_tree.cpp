//===----------------------------------------------------------------------===//
//
//                         BusTub
//
// b_plus_tree.cpp
//
// Identification: src/storage/index/b_plus_tree.cpp
//
// Copyright (c) 2015-2025, Carnegie Mellon University Database Group
//
//===----------------------------------------------------------------------===//

#include "storage/index/b_plus_tree.h"
#include <algorithm>
#include "buffer/traced_buffer_pool_manager.h"
#include "storage/index/b_plus_tree_debug.h"

namespace bustub {

FULL_INDEX_TEMPLATE_ARGUMENTS
BPLUSTREE_TYPE::BPlusTree(std::string name, page_id_t header_page_id, BufferPoolManager *buffer_pool_manager,
                          const KeyComparator &comparator, int leaf_max_size, int internal_max_size)
    : bpm_(std::make_shared<TracedBufferPoolManager>(buffer_pool_manager)),
      index_name_(std::move(name)),
      comparator_(std::move(comparator)),
      leaf_max_size_(leaf_max_size),
      internal_max_size_(internal_max_size),
      header_page_id_(header_page_id) {
  WritePageGuard guard = bpm_->WritePage(header_page_id_);
  auto root_page = guard.AsMut<BPlusTreeHeaderPage>();
  root_page->root_page_id_ = INVALID_PAGE_ID;
}

/**
 * @brief Helper function to decide whether current b+tree is empty
 * @return Returns true if this B+ tree has no keys and values.
 */
FULL_INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::IsEmpty() const -> bool {
  ReadPageGuard guard = bpm_->ReadPage(header_page_id_);
  auto header_page = guard.As<BPlusTreeHeaderPage>();
  return header_page->root_page_id_ == INVALID_PAGE_ID;
}

/*****************************************************************************
 * SEARCH
 *****************************************************************************/
/**
 * @brief Return the only value that associated with input key
 *
 * This method is used for point query
 *
 * @param key input key
 * @param[out] result vector that stores the only value that associated with input key, if the value exists
 * @return : true means key exists
 */
FULL_INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::GetValue(const KeyType &key, std::vector<ValueType> *result) -> bool {
  Context ctx;

  // Read header page to get root page id
  ReadPageGuard header_guard = bpm_->ReadPage(header_page_id_);
  auto header_page = header_guard.As<BPlusTreeHeaderPage>();
  ctx.root_page_id_ = header_page->root_page_id_;

  if (ctx.root_page_id_ == INVALID_PAGE_ID) {
    return false;
  }

  // Traverse down to find the leaf page
  page_id_t current_page_id = ctx.root_page_id_;
  header_guard.Drop();

  while (true) {
    ReadPageGuard guard = bpm_->ReadPage(current_page_id);
    auto page = guard.As<BPlusTreePage>();

    if (page->IsLeafPage()) {
      // Found leaf page, search for key
      auto leaf_page = guard.As<LeafPage>();
      int size = leaf_page->GetSize();

      // Binary search for the key
      int left = 0, right = size - 1;
      while (left <= right) {
        int mid = left + (right - left) / 2;
        int cmp = comparator_(leaf_page->KeyAt(mid), key);
        if (cmp == 0) {
          // Check if this key has a tombstone
          if (!leaf_page->HasTombstone(mid)) {
            result->push_back(leaf_page->ValueAt(mid));
            return true;
          }
          return false;
        }
        if (cmp < 0) {
          left = mid + 1;
        } else {
          right = mid - 1;
        }
      }
      return false;
    }

    // Internal page - find the child to follow
    auto internal_page = guard.As<InternalPage>();
    int size = internal_page->GetSize();

    // Binary search to find the appropriate child
    // Looking for the largest key that is <= search key
    int left = 1, right = size - 1;
    int child_index = 0;

    while (left <= right) {
      int mid = left + (right - left) / 2;
      int cmp = comparator_(internal_page->KeyAt(mid), key);
      if (cmp <= 0) {
        child_index = mid;
        left = mid + 1;
      } else {
        right = mid - 1;
      }
    }

    current_page_id = internal_page->ValueAt(child_index);
  }
}

/*****************************************************************************
 * INSERTION
 *****************************************************************************/
/**
 * @brief Insert constant key & value pair into b+ tree
 *
 * if current tree is empty, start new tree, update root page id and insert
 * entry; otherwise, insert into leaf page.
 *
 * @param key the key to insert
 * @param value the value associated with key
 * @return: since we only support unique key, if user try to insert duplicate
 * keys return false; otherwise, return true.
 */
FULL_INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::Insert(const KeyType &key, const ValueType &value) -> bool {
  Context ctx;

  // First try optimistic insert with read lock on header
  {
    ReadPageGuard header_guard = bpm_->ReadPage(header_page_id_);
    auto header_page = header_guard.As<BPlusTreeHeaderPage>();
    ctx.root_page_id_ = header_page->root_page_id_;

    // If tree is empty, need pessimistic path
    if (ctx.root_page_id_ == INVALID_PAGE_ID) {
      header_guard.Drop();
      // Fall through to pessimistic path
    } else {
      // Tree is not empty, try optimistic insert
      page_id_t current_page_id = ctx.root_page_id_;
      header_guard.Drop();  // Release header lock early for optimistic path

      // Traverse to leaf using read locks
      ReadPageGuard read_guard = bpm_->ReadPage(current_page_id);
      auto page = read_guard.As<BPlusTreePage>();

      while (!page->IsLeafPage()) {
        auto internal_page = read_guard.As<InternalPage>();
        int size = internal_page->GetSize();

        // Find child to follow
        int left = 1, right = size - 1;
        int child_index = 0;
        while (left <= right) {
          int mid = left + (right - left) / 2;
          if (comparator_(internal_page->KeyAt(mid), key) <= 0) {
            child_index = mid;
            left = mid + 1;
          } else {
            right = mid - 1;
          }
        }

        current_page_id = internal_page->ValueAt(child_index);
        read_guard = bpm_->ReadPage(current_page_id);
        page = read_guard.As<BPlusTreePage>();
      }

      // Now at leaf page
      auto leaf_page = read_guard.As<LeafPage>();

      // Check if we can do optimistic insert (leaf has space and won't split)
      if (leaf_page->GetSize() + 1 < leaf_page->GetMaxSize()) {
        page_id_t leaf_page_id = current_page_id;
        read_guard.Drop();

        // Reacquire just the leaf page with write lock
        WritePageGuard leaf_guard = bpm_->WritePage(leaf_page_id);
        auto leaf = leaf_guard.AsMut<LeafPage>();

        // Double check there's still space (could have changed)
        if (leaf->GetSize() + 1 < leaf->GetMaxSize()) {
          int size = leaf->GetSize();

          // Binary search to find insertion position
          int left = 0, right = size - 1;
          int insert_pos = size;

          while (left <= right) {
            int mid = left + (right - left) / 2;
            int cmp = comparator_(leaf->KeyAt(mid), key);
            if (cmp == 0) {
              // Duplicate key - but check if it has tombstone
              if (leaf->HasTombstone(mid)) {
                // Can reuse this slot - update value and remove tombstone
                leaf->SetValueAt(mid, value);
                // Need to remove the tombstone for this index
                size_t tombs[LEAF_PAGE_TOMB_CNT];
                size_t count = 0;
                for (size_t i = 0; i < leaf->GetNumTombstones(); i++) {
                  if (static_cast<int>(leaf->GetTombstoneAt(i)) != mid) {
                    tombs[count++] = leaf->GetTombstoneAt(i);
                  }
                }
                leaf->SetTombstones(tombs, count);
                return true;
              }
              return false;  // Duplicate key
            }
            if (cmp < 0) {
              left = mid + 1;
            } else {
              insert_pos = mid;
              right = mid - 1;
            }
          }

          // Shift elements and insert
          for (int i = size; i > insert_pos; i--) {
            leaf->SetKeyAt(i, leaf->KeyAt(i - 1));
            leaf->SetValueAt(i, leaf->ValueAt(i - 1));
          }

          // Update tombstone indices for shifted elements
          for (size_t i = 0; i < leaf->GetNumTombstones(); i++) {
            if (static_cast<int>(leaf->GetTombstoneAt(i)) >= insert_pos) {
              size_t tombs[LEAF_PAGE_TOMB_CNT];
              size_t count = leaf->GetNumTombstones();
              for (size_t j = 0; j < count; j++) {
                tombs[j] = leaf->GetTombstoneAt(j);
                if (static_cast<int>(tombs[j]) >= insert_pos) {
                  tombs[j]++;
                }
              }
              leaf->SetTombstones(tombs, count);
              break;
            }
          }

          leaf->SetKeyAt(insert_pos, key);
          leaf->SetValueAt(insert_pos, value);
          leaf->SetSize(size + 1);
          return true;
        }
        // else fall through to pessimistic
      }
      // else fall through to pessimistic
    }
  }

  // Pessimistic path: need write lock on header
  WritePageGuard header_guard = bpm_->WritePage(header_page_id_);
  auto header_page = header_guard.AsMut<BPlusTreeHeaderPage>();
  ctx.root_page_id_ = header_page->root_page_id_;
  ctx.header_page_ = std::move(header_guard);

  // If tree is empty, create a new root (leaf) page
  if (ctx.root_page_id_ == INVALID_PAGE_ID) {
    page_id_t new_page_id = bpm_->NewPage();
    WritePageGuard new_guard = bpm_->WritePage(new_page_id);
    auto new_leaf = new_guard.AsMut<LeafPage>();
    new_leaf->Init(leaf_max_size_);
    new_leaf->SetKeyAt(0, key);
    new_leaf->SetValueAt(0, value);
    new_leaf->SetSize(1);

    // Update header
    auto header = ctx.header_page_->AsMut<BPlusTreeHeaderPage>();
    header->root_page_id_ = new_page_id;
    return true;
  }

  // Tree is not empty, traverse to find the leaf
  page_id_t current_page_id = ctx.root_page_id_;

  // Need pessimistic insert - restart with write locks from root
  ctx.write_set_.clear();

  // Traverse to leaf, holding write locks on potentially splitting nodes
  current_page_id = ctx.root_page_id_;

  while (true) {
    WritePageGuard guard = bpm_->WritePage(current_page_id);
    auto page = guard.As<BPlusTreePage>();

    if (page->IsLeafPage()) {
      ctx.write_set_.push_back(std::move(guard));
      break;
    }

    auto internal_page = guard.As<InternalPage>();
    int size = internal_page->GetSize();

    // If this internal page is safe (won't split), release all ancestors
    if (size < internal_page->GetMaxSize()) {
      ctx.header_page_ = std::nullopt;
      while (!ctx.write_set_.empty()) {
        ctx.write_set_.pop_front();
      }
    }

    // Find child to follow
    int left = 1, right = size - 1;
    int child_index = 0;
    while (left <= right) {
      int mid = left + (right - left) / 2;
      if (comparator_(internal_page->KeyAt(mid), key) <= 0) {
        child_index = mid;
        left = mid + 1;
      } else {
        right = mid - 1;
      }
    }

    ctx.write_set_.push_back(std::move(guard));
    current_page_id = internal_page->ValueAt(child_index);
  }

  // Now insert into the leaf
  auto &leaf_guard = ctx.write_set_.back();
  auto leaf = leaf_guard.AsMut<LeafPage>();
  int size = leaf->GetSize();

  // Binary search to find insertion position and check for duplicate
  int left = 0, right = size - 1;
  int insert_pos = size;

  while (left <= right) {
    int mid = left + (right - left) / 2;
    int cmp = comparator_(leaf->KeyAt(mid), key);
    if (cmp == 0) {
      // Duplicate key - check tombstone
      if (leaf->HasTombstone(mid)) {
        leaf->SetValueAt(mid, value);
        // Remove tombstone
        size_t tombs[LEAF_PAGE_TOMB_CNT];
        size_t count = 0;
        for (size_t i = 0; i < leaf->GetNumTombstones(); i++) {
          if (static_cast<int>(leaf->GetTombstoneAt(i)) != mid) {
            tombs[count++] = leaf->GetTombstoneAt(i);
          }
        }
        leaf->SetTombstones(tombs, count);
        return true;
      }
      return false;
    }
    if (cmp < 0) {
      left = mid + 1;
    } else {
      insert_pos = mid;
      right = mid - 1;
    }
  }

  // Check if leaf needs to split
  if (size < leaf->GetMaxSize()) {
    // No split needed
    for (int i = size; i > insert_pos; i--) {
      leaf->SetKeyAt(i, leaf->KeyAt(i - 1));
      leaf->SetValueAt(i, leaf->ValueAt(i - 1));
    }

    // Update tombstone indices
    size_t tombs[LEAF_PAGE_TOMB_CNT];
    size_t count = leaf->GetNumTombstones();
    for (size_t i = 0; i < count; i++) {
      tombs[i] = leaf->GetTombstoneAt(i);
      if (static_cast<int>(tombs[i]) >= insert_pos) {
        tombs[i]++;
      }
    }
    leaf->SetTombstones(tombs, count);

    leaf->SetKeyAt(insert_pos, key);
    leaf->SetValueAt(insert_pos, value);
    leaf->SetSize(size + 1);
    return true;
  }

  // Leaf is full, need to split

  // Save original tombstones (in time order, oldest first)
  size_t orig_num_tombs = leaf->GetNumTombstones();
  std::vector<size_t> orig_tombs(orig_num_tombs);
  for (size_t i = 0; i < orig_num_tombs; i++) {
    orig_tombs[i] = leaf->GetTombstoneAt(i);
  }

  // Create temporary arrays to hold all data including new key
  std::vector<KeyType> temp_keys(size + 1);
  std::vector<ValueType> temp_values(size + 1);

  // Copy existing data with insertion
  for (int i = 0; i < size; i++) {
    int new_idx = i < insert_pos ? i : i + 1;
    temp_keys[new_idx] = leaf->KeyAt(i);
    temp_values[new_idx] = leaf->ValueAt(i);
  }
  temp_keys[insert_pos] = key;
  temp_values[insert_pos] = value;

  // Adjust tombstone indices for the insertion
  std::vector<size_t> adjusted_tombs(orig_num_tombs);
  for (size_t i = 0; i < orig_num_tombs; i++) {
    int old_idx = static_cast<int>(orig_tombs[i]);
    adjusted_tombs[i] = old_idx < insert_pos ? old_idx : old_idx + 1;
  }

  // Create new leaf page
  page_id_t new_leaf_id = bpm_->NewPage();
  WritePageGuard new_leaf_guard = bpm_->WritePage(new_leaf_id);
  auto new_leaf = new_leaf_guard.AsMut<LeafPage>();
  new_leaf->Init(leaf_max_size_);

  // Split the data
  int total = size + 1;
  int left_size = total / 2;
  int right_size = total - left_size;

  // Update old leaf with left half
  leaf->SetSize(left_size);
  leaf->ClearTombstones();
  for (int i = 0; i < left_size; i++) {
    leaf->SetKeyAt(i, temp_keys[i]);
    leaf->SetValueAt(i, temp_values[i]);
  }

  // Set up new leaf with right half
  new_leaf->SetSize(right_size);
  for (int i = 0; i < right_size; i++) {
    new_leaf->SetKeyAt(i, temp_keys[left_size + i]);
    new_leaf->SetValueAt(i, temp_values[left_size + i]);
  }

  // Distribute tombstones to left and right, maintaining time order
  // Tombstones going to left leaf (indices < left_size)
  size_t left_tombs[LEAF_PAGE_TOMB_CNT];
  size_t left_tomb_count = 0;
  // Tombstones going to right leaf (indices >= left_size)
  size_t right_tombs[LEAF_PAGE_TOMB_CNT];
  size_t right_tomb_count = 0;
  
  for (size_t i = 0; i < orig_num_tombs; i++) {
    size_t idx = adjusted_tombs[i];
    if (static_cast<int>(idx) < left_size) {
      if (left_tomb_count < static_cast<size_t>(LEAF_PAGE_TOMB_CNT)) {
        left_tombs[left_tomb_count++] = idx;
      }
    } else {
      if (right_tomb_count < static_cast<size_t>(LEAF_PAGE_TOMB_CNT)) {
        right_tombs[right_tomb_count++] = idx - left_size;  // Adjust for new leaf
      }
    }
  }
  
  leaf->SetTombstones(left_tombs, left_tomb_count);
  new_leaf->SetTombstones(right_tombs, right_tomb_count);

  // Update sibling pointers
  new_leaf->SetNextPageId(leaf->GetNextPageId());
  leaf->SetNextPageId(new_leaf_id);

  // Key to push up to parent
  KeyType push_up_key = new_leaf->KeyAt(0);
  page_id_t left_page_id = leaf_guard.GetPageId();
  page_id_t right_page_id = new_leaf_id;

  // Remove leaf from write set, we're done with it
  ctx.write_set_.pop_back();

  // Insert into parent
  while (true) {
    if (ctx.write_set_.empty()) {
      // Need to create new root
      page_id_t new_root_id = bpm_->NewPage();
      WritePageGuard new_root_guard = bpm_->WritePage(new_root_id);
      auto new_root = new_root_guard.AsMut<InternalPage>();
      new_root->Init(internal_max_size_);
      new_root->SetSize(2);
      new_root->SetValueAt(0, left_page_id);
      new_root->SetKeyAt(1, push_up_key);
      new_root->SetValueAt(1, right_page_id);

      // Update header
      auto header = ctx.header_page_->AsMut<BPlusTreeHeaderPage>();
      header->root_page_id_ = new_root_id;
      return true;
    }

    auto &parent_guard = ctx.write_set_.back();
    auto parent = parent_guard.AsMut<InternalPage>();
    int parent_size = parent->GetSize();

    if (parent_size < parent->GetMaxSize()) {
      // Parent has space, insert and we're done

      // Find position to insert
      int pos = parent_size;
      for (int i = 1; i < parent_size; i++) {
        if (comparator_(parent->KeyAt(i), push_up_key) > 0) {
          pos = i;
          break;
        }
      }

      // Shift elements
      for (int i = parent_size; i > pos; i--) {
        parent->SetKeyAt(i, parent->KeyAt(i - 1));
        parent->SetValueAt(i, parent->ValueAt(i - 1));
      }

      parent->SetKeyAt(pos, push_up_key);
      parent->SetValueAt(pos, right_page_id);
      parent->SetSize(parent_size + 1);
      return true;
    }

    // Parent needs to split too
    std::vector<KeyType> temp_parent_keys(parent_size + 1);
    std::vector<page_id_t> temp_parent_values(parent_size + 1);

    // Find insert position
    int pos = parent_size;
    for (int i = 1; i < parent_size; i++) {
      if (comparator_(parent->KeyAt(i), push_up_key) > 0) {
        pos = i;
        break;
      }
    }

    // Copy data
    for (int i = 0; i < parent_size; i++) {
      int dst = (i < pos) ? i : i + 1;
      temp_parent_keys[dst] = parent->KeyAt(i);
      temp_parent_values[dst] = parent->ValueAt(i);
    }
    temp_parent_keys[pos] = push_up_key;
    temp_parent_values[pos] = right_page_id;

    // Create new internal page
    page_id_t new_internal_id = bpm_->NewPage();
    WritePageGuard new_internal_guard = bpm_->WritePage(new_internal_id);
    auto new_internal = new_internal_guard.AsMut<InternalPage>();
    new_internal->Init(internal_max_size_);

    // Split
    int total_parent = parent_size + 1;
    int left_parent_size = total_parent / 2;
    int right_parent_size = total_parent - left_parent_size;

    // The middle key is pushed up
    push_up_key = temp_parent_keys[left_parent_size];

    // Update old internal page
    parent->SetSize(left_parent_size);
    for (int i = 0; i < left_parent_size; i++) {
      parent->SetKeyAt(i, temp_parent_keys[i]);
      parent->SetValueAt(i, temp_parent_values[i]);
    }

    // Set up new internal page
    new_internal->SetSize(right_parent_size);
    for (int i = 0; i < right_parent_size; i++) {
      new_internal->SetKeyAt(i, temp_parent_keys[left_parent_size + i]);
      new_internal->SetValueAt(i, temp_parent_values[left_parent_size + i]);
    }

    left_page_id = parent_guard.GetPageId();
    right_page_id = new_internal_id;

    ctx.write_set_.pop_back();
  }
}

/*****************************************************************************
 * REMOVE
 *****************************************************************************/
/**
 * @brief Delete key & value pair associated with input key
 * If current tree is empty, return immediately.
 * If not, User needs to first find the right leaf page as deletion target, then
 * delete entry from leaf page. Remember to deal with redistribute or merge if
 * necessary.
 *
 * @param key input key
 */
FULL_INDEX_TEMPLATE_ARGUMENTS
void BPLUSTREE_TYPE::Remove(const KeyType &key) {
  Context ctx;
  
  // Debug: Print NumTombs and LEAF_PAGE_TOMB_CNT
  std::cerr << "Remove: NumTombs=" << NumTombs << ", LEAF_PAGE_TOMB_CNT=" << LEAF_PAGE_TOMB_CNT << std::endl;

  // First try optimistic delete with read lock on header
  {
    ReadPageGuard header_guard = bpm_->ReadPage(header_page_id_);
    auto header_page = header_guard.As<BPlusTreeHeaderPage>();
    ctx.root_page_id_ = header_page->root_page_id_;

    if (ctx.root_page_id_ == INVALID_PAGE_ID) {
      return;  // Empty tree
    }

    page_id_t current_page_id = ctx.root_page_id_;
    header_guard.Drop();

    // Navigate to leaf using read locks
    ReadPageGuard read_guard = bpm_->ReadPage(current_page_id);
    auto page = read_guard.As<BPlusTreePage>();

    while (!page->IsLeafPage()) {
      auto internal_page = read_guard.As<InternalPage>();
      int size = internal_page->GetSize();

      int left = 1;
      int right = size - 1;
      int child_index = 0;
      while (left <= right) {
        int mid = left + (right - left) / 2;
        if (comparator_(internal_page->KeyAt(mid), key) <= 0) {
          child_index = mid;
          left = mid + 1;
        } else {
          right = mid - 1;
        }
      }

      current_page_id = internal_page->ValueAt(child_index);
      read_guard = bpm_->ReadPage(current_page_id);
      page = read_guard.As<BPlusTreePage>();
    }

    auto leaf_page = read_guard.As<LeafPage>();

    // Check if optimistic delete is safe
    bool is_root_leaf = (ctx.root_page_id_ == current_page_id);
    int effective_size = leaf_page->GetSize() - static_cast<int>(leaf_page->GetNumTombstones());
    bool will_become_empty = is_root_leaf && (effective_size <= 1);
    bool will_underflow = !is_root_leaf && (effective_size <= leaf_page->GetMinSize());

    std::cerr << "Optimistic check: is_root_leaf=" << is_root_leaf 
              << ", effective_size=" << effective_size 
              << ", min_size=" << leaf_page->GetMinSize()
              << ", will_become_empty=" << will_become_empty
              << ", will_underflow=" << will_underflow << std::endl;

    if (!will_become_empty && !will_underflow) {
      page_id_t leaf_page_id = current_page_id;
      read_guard.Drop();

      WritePageGuard leaf_guard = bpm_->WritePage(leaf_page_id);
      auto leaf = leaf_guard.AsMut<LeafPage>();

      // Find and delete the key
      int size = leaf->GetSize();
      int left = 0;
      int right = size - 1;
      int found_pos = -1;

      while (left <= right) {
        int mid = left + (right - left) / 2;
        int cmp = comparator_(leaf->KeyAt(mid), key);
        if (cmp == 0) {
          if (!leaf->HasTombstone(mid)) {
            found_pos = mid;
          }
          break;
        }
        if (cmp < 0) {
          left = mid + 1;
        } else {
          right = mid - 1;
        }
      }

      if (found_pos == -1) {
        return;  // Key not found
      }

      // Add tombstone or physically delete
      if (LEAF_PAGE_TOMB_CNT > 0) {
        // If tombstone buffer is full, first process oldest tombstone
        if (leaf->IsTombstoneFull()) {
          int oldest = leaf->PopOldestTombstone();
          if (oldest != -1) {
            // Physically delete the oldest tombstoned entry
            int current_size = leaf->GetSize();
            for (int i = oldest; i < current_size - 1; i++) {
              leaf->SetKeyAt(i, leaf->KeyAt(i + 1));
              leaf->SetValueAt(i, leaf->ValueAt(i + 1));
            }
            leaf->SetSize(current_size - 1);
            leaf->UpdateTombstonesAfterDelete(oldest);
            // Adjust found_pos if needed
            if (found_pos > oldest) {
              found_pos--;
            }
          }
        }
        // Now add tombstone for current key
        std::cerr << "Optimistic: Adding tombstone at " << found_pos << ", num_tombs=" << leaf->GetNumTombstones() << std::endl;
        leaf->AddTombstone(found_pos);
        std::cerr << "After add: num_tombs=" << leaf->GetNumTombstones() << std::endl;
      } else {
        // No tombstone buffer, physically delete immediately
        std::cerr << "Optimistic: Physical delete at " << found_pos << std::endl;
        for (int i = found_pos; i < size - 1; i++) {
          leaf->SetKeyAt(i, leaf->KeyAt(i + 1));
          leaf->SetValueAt(i, leaf->ValueAt(i + 1));
        }
        leaf->SetSize(size - 1);
      }
      return;
    }
  }

  // Pessimistic delete path - need to hold locks from root
  WritePageGuard header_write_guard = bpm_->WritePage(header_page_id_);
  auto header_page = header_write_guard.AsMut<BPlusTreeHeaderPage>();
  ctx.root_page_id_ = header_page->root_page_id_;
  ctx.header_page_ = std::move(header_write_guard);

  if (ctx.root_page_id_ == INVALID_PAGE_ID) {
    return;  // Empty tree (race condition)
  }

  ctx.write_set_.clear();
  std::vector<int> child_indices;

  page_id_t current_page_id = ctx.root_page_id_;

  // Traverse to leaf, keeping write locks on all pages in the path
  while (true) {
    WritePageGuard guard = bpm_->WritePage(current_page_id);
    auto page = guard.As<BPlusTreePage>();

    if (page->IsLeafPage()) {
      ctx.write_set_.push_back(std::move(guard));
      break;
    }

    auto internal_page = guard.As<InternalPage>();
    int size = internal_page->GetSize();

    // Find child to follow
    int left = 1;
    int right = size - 1;
    int child_index = 0;
    while (left <= right) {
      int mid = left + (right - left) / 2;
      if (comparator_(internal_page->KeyAt(mid), key) <= 0) {
        child_index = mid;
        left = mid + 1;
      } else {
        right = mid - 1;
      }
    }

    child_indices.push_back(child_index);
    ctx.write_set_.push_back(std::move(guard));
    current_page_id = internal_page->ValueAt(child_index);
  }

  // Delete from leaf
  auto &leaf_guard = ctx.write_set_.back();
  auto leaf = leaf_guard.AsMut<LeafPage>();
  
  std::cerr << "Pessimistic path: leaf=" << static_cast<const void*>(leaf) 
            << ", page_id=" << leaf_guard.GetPageId()
            << ", size=" << leaf->GetSize() 
            << ", num_tombs=" << leaf->GetNumTombstones() << std::endl;

  // Find the key
  int size = leaf->GetSize();
  int left = 0;
  int right = size - 1;
  int found_pos = -1;

  while (left <= right) {
    int mid = left + (right - left) / 2;
    int cmp = comparator_(leaf->KeyAt(mid), key);
    if (cmp == 0) {
      if (!leaf->HasTombstone(mid)) {
        found_pos = mid;
      }
      break;
    }
    if (cmp < 0) {
      left = mid + 1;
    } else {
      right = mid - 1;
    }
  }

  if (found_pos == -1) {
    return;  // Key not found
  }

  // In pessimistic path, we also try to use tombstone first
  if (LEAF_PAGE_TOMB_CNT > 0) {
    // If tombstone buffer is full, physically delete the oldest entry first
    bool did_physical_delete = false;
    if (leaf->IsTombstoneFull()) {
      int oldest = leaf->PopOldestTombstone();
      if (oldest != -1) {
        int current_size = leaf->GetSize();
        for (int i = oldest; i < current_size - 1; i++) {
          leaf->SetKeyAt(i, leaf->KeyAt(i + 1));
          leaf->SetValueAt(i, leaf->ValueAt(i + 1));
        }
        leaf->SetSize(current_size - 1);
        leaf->UpdateTombstonesAfterDelete(oldest);
        did_physical_delete = true;
        // Adjust found_pos if needed
        if (found_pos > oldest) {
          found_pos--;
        }
      }
    }
    
    // Now add tombstone for current key
    std::cerr << "Pessimistic: Adding tombstone at " << found_pos << ", num_tombs=" << leaf->GetNumTombstones() << ", leaf=" << static_cast<const void*>(leaf) << std::endl;
    leaf->AddTombstone(found_pos);
    std::cerr << "After add: num_tombs=" << leaf->GetNumTombstones() << ", leaf=" << static_cast<const void*>(leaf) << std::endl;
    
    // Only check underflow if we actually did a physical delete
    if (!did_physical_delete) {
      // No physical delete happened, no need to check underflow
      std::cerr << "No physical delete, returning with tombstones. num_tombs=" << leaf->GetNumTombstones() << std::endl;
      return;
    }
    
    // Check if physical delete caused underflow
    size = leaf->GetSize();
    if (ctx.write_set_.size() == 1) {
      // Root is a leaf
      if (size == 0) {
        // Also need to clear remaining tombstones (shouldn't happen but just in case)
        auto header = ctx.header_page_->AsMut<BPlusTreeHeaderPage>();
        page_id_t old_root_id = header->root_page_id_;
        header->root_page_id_ = INVALID_PAGE_ID;
        ctx.write_set_.pop_back();
        bpm_->DeletePage(old_root_id);
      }
      return;
    }
    
    // For non-root leaf, check if physical size causes underflow
    std::cerr << "After physical delete: size=" << size << ", min_size=" << leaf->GetMinSize() << std::endl;
    if (size >= leaf->GetMinSize()) {
      std::cerr << "No underflow, returning with tombstones. num_tombs=" << leaf->GetNumTombstones() << std::endl;
      return;  // No underflow
    }
    
    std::cerr << "UNDERFLOW! Need coalesce/redistribute, keeping tombstones for merge handling" << std::endl;
    // Don't clear tombstones here - let the coalesce/redistribute code handle them
    // The tombstones will be processed according to Task.md rules in the merge/redistribute logic
  } else {
    // No tombstone buffer, physically delete immediately
    size = leaf->GetSize();
    for (int i = found_pos; i < size - 1; i++) {
      leaf->SetKeyAt(i, leaf->KeyAt(i + 1));
      leaf->SetValueAt(i, leaf->ValueAt(i + 1));
    }
    leaf->SetSize(size - 1);
    size--;
  }

  // Handle underflow for non-root leaf
  if (ctx.write_set_.size() == 1) {
    // Root is a leaf
    if (size == 0) {
      // Tree becomes empty
      auto header = ctx.header_page_->AsMut<BPlusTreeHeaderPage>();
      page_id_t old_root_id = header->root_page_id_;
      header->root_page_id_ = INVALID_PAGE_ID;
      ctx.write_set_.pop_back();
      bpm_->DeletePage(old_root_id);
    }
    return;
  }

  // Check if underflow
  if (size >= leaf->GetMinSize()) {
    return;  // No underflow
  }

  // Need to handle underflow
  page_id_t leaf_page_id = leaf_guard.GetPageId();
  
  // Move the leaf guard out before popping from write_set
  // This ensures we keep the page locked and the modifications preserved
  WritePageGuard held_leaf_guard = std::move(ctx.write_set_.back());
  ctx.write_set_.pop_back();
  
  std::cerr << "After move: held_leaf_guard is valid, write_set size=" << ctx.write_set_.size() << std::endl;
  auto debug_leaf = held_leaf_guard.AsMut<LeafPage>();
  std::cerr << "held_leaf num_tombs=" << debug_leaf->GetNumTombstones() << ", leaf=" << static_cast<const void*>(debug_leaf) << std::endl;

  // Recursively handle underflow up the tree
  while (!ctx.write_set_.empty()) {
    std::cerr << "In underflow loop, write_set size=" << ctx.write_set_.size() << std::endl;
    auto &parent_guard = ctx.write_set_.back();
    auto parent = parent_guard.AsMut<InternalPage>();
    int child_index = child_indices.back();
    child_indices.pop_back();

    std::cerr << "child_index=" << child_index << ", parent_size=" << parent->GetSize() << std::endl;

    // Get siblings
    page_id_t left_sibling_id = INVALID_PAGE_ID;
    page_id_t right_sibling_id = INVALID_PAGE_ID;

    if (child_index > 0) {
      left_sibling_id = parent->ValueAt(child_index - 1);
    }
    if (child_index < parent->GetSize() - 1) {
      right_sibling_id = parent->ValueAt(child_index + 1);
    }

    std::cerr << "left_sibling_id=" << left_sibling_id << ", right_sibling_id=" << right_sibling_id << std::endl;

    bool merged = false;
    page_id_t page_to_delete = INVALID_PAGE_ID;

    // Try to coalesce or redistribute with siblings
    if (left_sibling_id != INVALID_PAGE_ID) {
      WritePageGuard left_guard = bpm_->WritePage(left_sibling_id);
      // Use the held guard for the current leaf instead of re-fetching
      auto curr_leaf = held_leaf_guard.AsMut<LeafPage>();

      if (left_guard.As<BPlusTreePage>()->IsLeafPage()) {
        auto left_sibling = left_guard.AsMut<LeafPage>();

        int left_size = left_sibling->GetSize();
        int curr_size = curr_leaf->GetSize();

        std::cerr << "Coalesce/Redistribute check with left: left_size=" << left_size 
                  << ", left_tombs=" << left_sibling->GetNumTombstones()
                  << ", curr_size=" << curr_size 
                  << ", curr_tombs=" << curr_leaf->GetNumTombstones()
                  << ", max_size=" << left_sibling->GetMaxSize() << std::endl;

        // Use PHYSICAL size for coalesce decision - can we fit all entries in one page?
        if (left_size + curr_size < left_sibling->GetMaxSize()) {
          std::cerr << "Choosing COALESCE with left" << std::endl;
          // Apply tombstones on LEFT_SIBLING (recipient) first per Task.md
          while (left_sibling->GetNumTombstones() > 0) {
            int tomb_idx = left_sibling->PopOldestTombstone();
            int sib_size = left_sibling->GetSize();
            for (int i = tomb_idx; i < sib_size - 1; i++) {
              left_sibling->SetKeyAt(i, left_sibling->KeyAt(i + 1));
              left_sibling->SetValueAt(i, left_sibling->ValueAt(i + 1));
            }
            left_sibling->SetSize(sib_size - 1);
            left_sibling->UpdateTombstonesAfterDelete(tomb_idx);
          }

          // Apply tombstones on current (source)
          while (curr_leaf->GetNumTombstones() > 0) {
            int tomb_idx = curr_leaf->PopOldestTombstone();
            int curr_sz = curr_leaf->GetSize();
            for (int i = tomb_idx; i < curr_sz - 1; i++) {
              curr_leaf->SetKeyAt(i, curr_leaf->KeyAt(i + 1));
              curr_leaf->SetValueAt(i, curr_leaf->ValueAt(i + 1));
            }
            curr_leaf->SetSize(curr_sz - 1);
            curr_leaf->UpdateTombstonesAfterDelete(tomb_idx);
          }

          left_size = left_sibling->GetSize();
          curr_size = curr_leaf->GetSize();
          
          // Coalesce: merge current into left
          for (int i = 0; i < curr_size; i++) {
            left_sibling->SetKeyAt(left_size + i, curr_leaf->KeyAt(i));
            left_sibling->SetValueAt(left_size + i, curr_leaf->ValueAt(i));
          }
          left_sibling->SetSize(left_size + curr_size);
          left_sibling->SetNextPageId(curr_leaf->GetNextPageId());
          merged = true;
          page_to_delete = leaf_page_id;
        } else if (left_size > left_sibling->GetMinSize()) {
          // Redistribute from left - use PHYSICAL size for decision
          // Keep tombstones, just borrow an entry from left sibling
          
          curr_size = curr_leaf->GetSize();
          left_size = left_sibling->GetSize();
          
          // Find the entry to borrow from left (last non-tombstoned entry)
          int borrow_idx = left_size - 1;
          while (borrow_idx >= 0 && left_sibling->HasTombstone(borrow_idx)) {
            // Process this tombstone (physically delete)
            left_sibling->RemoveTombstone(borrow_idx);
            for (int i = borrow_idx; i < left_size - 1; i++) {
              left_sibling->SetKeyAt(i, left_sibling->KeyAt(i + 1));
              left_sibling->SetValueAt(i, left_sibling->ValueAt(i + 1));
            }
            left_sibling->SetSize(--left_size);
            left_sibling->UpdateTombstonesAfterDelete(borrow_idx);
            borrow_idx = left_size - 1;
          }
          
          // Shift curr_leaf entries to make room at position 0
          // But first, adjust curr_leaf's tombstones for the shift
          size_t num_tombs = curr_leaf->GetNumTombstones();
          size_t tombs[LEAF_PAGE_TOMB_CNT];
          for (size_t i = 0; i < num_tombs; i++) {
            tombs[i] = curr_leaf->GetTombstoneAt(i) + 1;  // All indices shift right by 1
          }
          
          for (int i = curr_size; i > 0; i--) {
            curr_leaf->SetKeyAt(i, curr_leaf->KeyAt(i - 1));
            curr_leaf->SetValueAt(i, curr_leaf->ValueAt(i - 1));
          }
          // Borrow the entry
          curr_leaf->SetKeyAt(0, left_sibling->KeyAt(borrow_idx));
          curr_leaf->SetValueAt(0, left_sibling->ValueAt(borrow_idx));
          curr_leaf->SetSize(curr_size + 1);
          curr_leaf->SetTombstones(tombs, num_tombs);
          
          left_sibling->SetSize(left_size - 1);
          parent->SetKeyAt(child_index, curr_leaf->KeyAt(0));
          return;
        }
      } else {
        // Internal node handling - need to re-fetch as internal page
        WritePageGuard curr_internal_guard = bpm_->WritePage(leaf_page_id);
        auto left_sibling = left_guard.AsMut<InternalPage>();
        auto curr_internal = curr_internal_guard.AsMut<InternalPage>();

        int left_size = left_sibling->GetSize();
        int curr_size = curr_internal->GetSize();

        if (left_size + curr_size < left_sibling->GetMaxSize()) {
          // Coalesce internal nodes
          left_sibling->SetKeyAt(left_size, parent->KeyAt(child_index));
          left_sibling->SetValueAt(left_size, curr_internal->ValueAt(0));
          for (int i = 1; i < curr_size; i++) {
            left_sibling->SetKeyAt(left_size + i, curr_internal->KeyAt(i));
            left_sibling->SetValueAt(left_size + i, curr_internal->ValueAt(i));
          }
          left_sibling->SetSize(left_size + curr_size);
          merged = true;
          page_to_delete = leaf_page_id;
        } else if (left_size > left_sibling->GetMinSize()) {
          // Redistribute from left internal sibling
          for (int i = curr_size; i > 0; i--) {
            curr_internal->SetKeyAt(i, curr_internal->KeyAt(i - 1));
            curr_internal->SetValueAt(i, curr_internal->ValueAt(i - 1));
          }
          curr_internal->SetValueAt(0, left_sibling->ValueAt(left_size - 1));
          curr_internal->SetKeyAt(0, parent->KeyAt(child_index));
          curr_internal->SetSize(curr_size + 1);
          parent->SetKeyAt(child_index, left_sibling->KeyAt(left_size - 1));
          left_sibling->SetSize(left_size - 1);
          return;
        }
      }
    }

    if (!merged && right_sibling_id != INVALID_PAGE_ID) {
      std::cerr << "Trying right sibling redistribute/coalesce" << std::endl;
      // Use held_leaf_guard for current leaf, only fetch right sibling
      WritePageGuard right_guard = bpm_->WritePage(right_sibling_id);

      if (held_leaf_guard.As<BPlusTreePage>()->IsLeafPage()) {
        auto curr_leaf = held_leaf_guard.AsMut<LeafPage>();
        auto right_sibling = right_guard.AsMut<LeafPage>();

        int curr_size = curr_leaf->GetSize();
        int right_size = right_sibling->GetSize();
        
        std::cerr << "Right sibling: curr_size=" << curr_size << ", curr_tombs=" << curr_leaf->GetNumTombstones()
                  << ", right_size=" << right_size << ", right_tombs=" << right_sibling->GetNumTombstones() << std::endl;

        // Use PHYSICAL size for coalesce decision - can we fit all entries in one page?
        if (curr_size + right_size < curr_leaf->GetMaxSize()) {
          // Coalesce: need to apply all tombstones first
          // Apply tombstones on CURRENT (recipient) first per Task.md
          while (curr_leaf->GetNumTombstones() > 0) {
            int tomb_idx = curr_leaf->PopOldestTombstone();
            int curr_sz = curr_leaf->GetSize();
            for (int i = tomb_idx; i < curr_sz - 1; i++) {
              curr_leaf->SetKeyAt(i, curr_leaf->KeyAt(i + 1));
              curr_leaf->SetValueAt(i, curr_leaf->ValueAt(i + 1));
            }
            curr_leaf->SetSize(curr_sz - 1);
            curr_leaf->UpdateTombstonesAfterDelete(tomb_idx);
          }

          // Apply tombstones on right sibling (source)
          while (right_sibling->GetNumTombstones() > 0) {
            int tomb_idx = right_sibling->PopOldestTombstone();
            int sib_size = right_sibling->GetSize();
            for (int i = tomb_idx; i < sib_size - 1; i++) {
              right_sibling->SetKeyAt(i, right_sibling->KeyAt(i + 1));
              right_sibling->SetValueAt(i, right_sibling->ValueAt(i + 1));
            }
            right_sibling->SetSize(sib_size - 1);
            right_sibling->UpdateTombstonesAfterDelete(tomb_idx);
          }

          curr_size = curr_leaf->GetSize();
          right_size = right_sibling->GetSize();
          
          // Coalesce: merge right into current
          for (int i = 0; i < right_size; i++) {
            curr_leaf->SetKeyAt(curr_size + i, right_sibling->KeyAt(i));
            curr_leaf->SetValueAt(curr_size + i, right_sibling->ValueAt(i));
          }
          curr_leaf->SetSize(curr_size + right_size);
          curr_leaf->SetNextPageId(right_sibling->GetNextPageId());
          merged = true;
          page_to_delete = right_sibling_id;
          child_index++;  // Remove right sibling's entry from parent
        } else if (right_size > right_sibling->GetMinSize()) {
          // Redistribute from right - use PHYSICAL size for decision
          // Keep tombstones, just move one entry
          std::cerr << "Entering REDISTRIBUTE from right branch" << std::endl;
          
          curr_size = curr_leaf->GetSize();
          right_size = right_sibling->GetSize();
          
          // Find the first non-tombstoned entry in right sibling
          int borrow_idx = 0;
          while (borrow_idx < right_size && right_sibling->HasTombstone(borrow_idx)) {
            // Process this tombstone (physically delete)
            right_sibling->RemoveTombstone(borrow_idx);
            for (int i = borrow_idx; i < right_size - 1; i++) {
              right_sibling->SetKeyAt(i, right_sibling->KeyAt(i + 1));
              right_sibling->SetValueAt(i, right_sibling->ValueAt(i + 1));
            }
            right_sibling->SetSize(--right_size);
            right_sibling->UpdateTombstonesAfterDelete(borrow_idx);
            // borrow_idx stays the same since we shifted everything left
          }
          
          // Borrow the entry - append to curr_leaf (no need to shift curr_leaf's tombstones)
          std::cerr << "Borrowing: curr_size=" << curr_size << ", borrowing key from right[0]" << std::endl;
          std::cerr << "held_leaf_guard page_id=" << held_leaf_guard.GetPageId() << ", curr_leaf=" << static_cast<const void*>(curr_leaf) << std::endl;
          std::cerr << "Before SetSize: curr_leaf->GetSize()=" << curr_leaf->GetSize() << std::endl;
          curr_leaf->SetKeyAt(curr_size, right_sibling->KeyAt(0));
          curr_leaf->SetValueAt(curr_size, right_sibling->ValueAt(0));
          curr_leaf->SetSize(curr_size + 1);
          std::cerr << "After borrow: curr_leaf size=" << curr_leaf->GetSize() << ", page_id=" << held_leaf_guard.GetPageId() << std::endl;
          // Verify by re-reading from held_leaf_guard
          auto verify_leaf = held_leaf_guard.AsMut<LeafPage>();
          std::cerr << "Verify: verify_leaf=" << static_cast<const void*>(verify_leaf) << ", size=" << verify_leaf->GetSize() << std::endl;
          
          // Remove borrowed entry from right sibling and update its tombstones
          size_t num_right_tombs = right_sibling->GetNumTombstones();
          size_t right_tombs[LEAF_PAGE_TOMB_CNT];
          for (size_t i = 0; i < num_right_tombs; i++) {
            // All tombstone indices shift left by 1 since we're removing index 0
            right_tombs[i] = right_sibling->GetTombstoneAt(i) - 1;
          }
          
          for (int i = 0; i < right_size - 1; i++) {
            right_sibling->SetKeyAt(i, right_sibling->KeyAt(i + 1));
            right_sibling->SetValueAt(i, right_sibling->ValueAt(i + 1));
          }
          right_sibling->SetSize(right_size - 1);
          right_sibling->SetTombstones(right_tombs, num_right_tombs);
          
          parent->SetKeyAt(child_index + 1, right_sibling->KeyAt(0));
          std::cerr << "Before return: held_leaf size=" << held_leaf_guard.AsMut<LeafPage>()->GetSize() << std::endl;
          held_leaf_guard.Flush();  // Explicitly flush to disk
          return;
        }
      } else {
        // Internal node - need to re-fetch since we're dealing with internal page
        WritePageGuard curr_internal_guard = bpm_->WritePage(leaf_page_id);
        auto curr_internal = curr_internal_guard.AsMut<InternalPage>();
        auto right_sibling = right_guard.AsMut<InternalPage>();

        int curr_size = curr_internal->GetSize();
        int right_size = right_sibling->GetSize();

        if (curr_size + right_size < curr_internal->GetMaxSize()) {
          // Coalesce internal nodes
          curr_internal->SetKeyAt(curr_size, parent->KeyAt(child_index + 1));
          curr_internal->SetValueAt(curr_size, right_sibling->ValueAt(0));
          for (int i = 1; i < right_size; i++) {
            curr_internal->SetKeyAt(curr_size + i, right_sibling->KeyAt(i));
            curr_internal->SetValueAt(curr_size + i, right_sibling->ValueAt(i));
          }
          curr_internal->SetSize(curr_size + right_size);
          merged = true;
          page_to_delete = right_sibling_id;
          child_index++;
        } else if (right_size > right_sibling->GetMinSize()) {
          // Redistribute from right internal sibling
          curr_internal->SetKeyAt(curr_size, parent->KeyAt(child_index + 1));
          curr_internal->SetValueAt(curr_size, right_sibling->ValueAt(0));
          curr_internal->SetSize(curr_size + 1);
          parent->SetKeyAt(child_index + 1, right_sibling->KeyAt(1));
          for (int i = 0; i < right_size - 1; i++) {
            right_sibling->SetKeyAt(i, right_sibling->KeyAt(i + 1));
            right_sibling->SetValueAt(i, right_sibling->ValueAt(i + 1));
          }
          right_sibling->SetSize(right_size - 1);
          return;
        }
      }
    }

    if (merged) {
      // Remove entry from parent
      for (int i = child_index; i < parent->GetSize() - 1; i++) {
        parent->SetKeyAt(i, parent->KeyAt(i + 1));
        parent->SetValueAt(i, parent->ValueAt(i + 1));
      }
      parent->SetSize(parent->GetSize() - 1);
      bpm_->DeletePage(page_to_delete);

      // Check if parent needs adjustment
      int parent_size = parent->GetSize();
      
      // If parent is root and has only one child, make child the new root
      if (ctx.write_set_.size() == 1 && parent_size == 1) {
        auto header = ctx.header_page_->AsMut<BPlusTreeHeaderPage>();
        page_id_t old_root_id = header->root_page_id_;
        header->root_page_id_ = parent->ValueAt(0);
        ctx.write_set_.pop_back();
        bpm_->DeletePage(old_root_id);
        return;
      }

      // Check for underflow
      if (ctx.write_set_.size() > 1 && parent_size < parent->GetMinSize()) {
        // Continue with parent - need to update held guard for the new node
        leaf_page_id = parent_guard.GetPageId();
        held_leaf_guard = std::move(ctx.write_set_.back());
        ctx.write_set_.pop_back();
        continue;
      }
    }
    return;
  }
}

/*****************************************************************************
 * INDEX ITERATOR
 *****************************************************************************/
/**
 * @brief Input parameter is void, find the leftmost leaf page first, then construct
 * index iterator
 *
 * You may want to implement this while implementing Task #3.
 *
 * @return : index iterator
 */
FULL_INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::Begin() -> INDEXITERATOR_TYPE {
  ReadPageGuard header_guard = bpm_->ReadPage(header_page_id_);
  auto header_page = header_guard.As<BPlusTreeHeaderPage>();
  page_id_t root_page_id = header_page->root_page_id_;
  header_guard.Drop();

  if (root_page_id == INVALID_PAGE_ID) {
    return INDEXITERATOR_TYPE(bpm_.get(), INVALID_PAGE_ID, 0);
  }

  // Find leftmost leaf
  page_id_t current_page_id = root_page_id;
  while (true) {
    ReadPageGuard guard = bpm_->ReadPage(current_page_id);
    auto page = guard.As<BPlusTreePage>();

    if (page->IsLeafPage()) {
      auto leaf = guard.As<LeafPage>();
      // Find first non-tombstoned entry
      for (int i = 0; i < leaf->GetSize(); i++) {
        if (!leaf->HasTombstone(i)) {
          return INDEXITERATOR_TYPE(bpm_.get(), current_page_id, i);
        }
      }
      // All entries tombstoned, move to next leaf
      page_id_t next = leaf->GetNextPageId();
      if (next == INVALID_PAGE_ID) {
        return INDEXITERATOR_TYPE(bpm_.get(), INVALID_PAGE_ID, 0);
      }
      current_page_id = next;
      continue;
    }

    auto internal_page = guard.As<InternalPage>();
    current_page_id = internal_page->ValueAt(0);
  }
}

/**
 * @brief Input parameter is low key, find the leaf page that contains the input key
 * first, then construct index iterator
 * @return : index iterator
 */
FULL_INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::Begin(const KeyType &key) -> INDEXITERATOR_TYPE {
  ReadPageGuard header_guard = bpm_->ReadPage(header_page_id_);
  auto header_page = header_guard.As<BPlusTreeHeaderPage>();
  page_id_t root_page_id = header_page->root_page_id_;
  header_guard.Drop();

  if (root_page_id == INVALID_PAGE_ID) {
    return INDEXITERATOR_TYPE(bpm_.get(), INVALID_PAGE_ID, 0);
  }

  // Find leaf containing key
  page_id_t current_page_id = root_page_id;
  while (true) {
    ReadPageGuard guard = bpm_->ReadPage(current_page_id);
    auto page = guard.As<BPlusTreePage>();

    if (page->IsLeafPage()) {
      auto leaf = guard.As<LeafPage>();
      int size = leaf->GetSize();

      // Binary search for key
      int left = 0, right = size - 1;
      int pos = size;  // Position where key would be

      while (left <= right) {
        int mid = left + (right - left) / 2;
        int cmp = comparator_(leaf->KeyAt(mid), key);
        if (cmp >= 0) {
          pos = mid;
          right = mid - 1;
        } else {
          left = mid + 1;
        }
      }

      // Find first non-tombstoned entry at or after pos
      while (pos < size && leaf->HasTombstone(pos)) {
        pos++;
      }

      if (pos < size) {
        return INDEXITERATOR_TYPE(bpm_.get(), current_page_id, pos);
      }

      // Move to next leaf
      page_id_t next = leaf->GetNextPageId();
      if (next == INVALID_PAGE_ID) {
        return INDEXITERATOR_TYPE(bpm_.get(), INVALID_PAGE_ID, 0);
      }
      current_page_id = next;
      // Continue search in next leaf
      continue;
    }

    auto internal_page = guard.As<InternalPage>();
    int size = internal_page->GetSize();

    int left = 1, right = size - 1;
    int child_index = 0;
    while (left <= right) {
      int mid = left + (right - left) / 2;
      if (comparator_(internal_page->KeyAt(mid), key) <= 0) {
        child_index = mid;
        left = mid + 1;
      } else {
        right = mid - 1;
      }
    }

    current_page_id = internal_page->ValueAt(child_index);
  }
}

/**
 * @brief Input parameter is void, construct an index iterator representing the end
 * of the key/value pair in the leaf node
 * @return : index iterator
 */
FULL_INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::End() -> INDEXITERATOR_TYPE { return INDEXITERATOR_TYPE(bpm_.get(), INVALID_PAGE_ID, 0); }

/**
 * @return Page id of the root of this tree
 *
 * You may want to implement this while implementing Task #3.
 */
FULL_INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::GetRootPageId() -> page_id_t {
  ReadPageGuard guard = bpm_->ReadPage(header_page_id_);
  auto header_page = guard.As<BPlusTreeHeaderPage>();
  return header_page->root_page_id_;
}

template class BPlusTree<GenericKey<4>, RID, GenericComparator<4>>;

template class BPlusTree<GenericKey<8>, RID, GenericComparator<8>>;
template class BPlusTree<GenericKey<8>, RID, GenericComparator<8>, 3>;
template class BPlusTree<GenericKey<8>, RID, GenericComparator<8>, 2>;
template class BPlusTree<GenericKey<8>, RID, GenericComparator<8>, 1>;
template class BPlusTree<GenericKey<8>, RID, GenericComparator<8>, -1>;

template class BPlusTree<GenericKey<16>, RID, GenericComparator<16>>;

template class BPlusTree<GenericKey<32>, RID, GenericComparator<32>>;

template class BPlusTree<GenericKey<64>, RID, GenericComparator<64>>;

}  // namespace bustub
