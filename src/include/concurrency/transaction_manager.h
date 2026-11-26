//===----------------------------------------------------------------------===//
//
//                         BusTub
//
// transaction_manager.h
//
// Identification: src/include/concurrency/transaction_manager.h
//
// Copyright (c) 2015-2025, Carnegie Mellon University Database Group
//
//===----------------------------------------------------------------------===//

#pragma once

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>  // NOLINT
#include <optional>
#include <shared_mutex>
#include <tuple>
#include <unordered_map>
#include <unordered_set>

#include "catalog/schema.h"
#include "common/config.h"
#include "concurrency/transaction.h"
#include "concurrency/watermark.h"
#include "recovery/log_manager.h"
#include "storage/table/table_heap.h"
#include "storage/table/tuple.h"

namespace bustub {
/**
 * TransactionManager 负责追踪系统中所有正在运行和已提交的事务。
 */
class TransactionManager {
 public:
  TransactionManager() = default;
  ~TransactionManager() = default;

  auto Begin(IsolationLevel isolation_level = IsolationLevel::SNAPSHOT_ISOLATION) -> Transaction *;

  auto Commit(Transaction *txn) -> bool;

  void Abort(Transaction *txn);

  auto UpdateUndoLink(RID rid, std::optional<UndoLink> prev_link,
                      std::function<bool(std::optional<UndoLink>)> &&check = nullptr) -> bool;

  auto GetUndoLink(RID rid) -> std::optional<UndoLink>;

  auto GetUndoLogOptional(UndoLink link) -> std::optional<UndoLog>;

  auto GetUndoLog(UndoLink link) -> UndoLog;

  /** @brief 获取系统中最小的读时间戳（watermark）。 */
  auto GetWatermark() -> timestamp_t { return running_txns_.GetWatermark(); }

  void GarbageCollection();

  /** 保护 txn_map_ 的读写锁 */
  std::shared_mutex txn_map_mutex_;
  /** 保存所有事务（运行中或已提交） */
  std::unordered_map<txn_id_t, std::shared_ptr<Transaction>> txn_map_;

  struct PageVersionInfo {
    /** 保护当前页版本映射表的读写锁 */
    std::shared_mutex mutex_;
    /** 存储该页所有 slot 的前序版本链接。注意：切勿使用 `[x]` 访问，因为键不存在时会自动插入默认元素，应改用
     * `find`。
     */
    std::unordered_map<slot_offset_t, UndoLink> prev_link_;
  };

  /** 保护 version_info_ 的读写锁 */
  std::shared_mutex version_info_mutex_;
  /** 存储 TableHeap 中每个 Tuple 的前序版本链接。切勿直接访问此字段，请使用
   * `transaction_manager_impl.cpp` 中的辅助函数。 */
  std::unordered_map<page_id_t, std::shared_ptr<PageVersionInfo>> version_info_;

  /** 记录所有运行中事务的 read_ts，用于支持垃圾回收（GC）。 */
  Watermark running_txns_{0};

  /** 同一时刻只允许一个事务提交 */
  std::mutex commit_mutex_;
  /** 最近一次提交的时间戳（last committed timestamp）。 */
  std::atomic<timestamp_t> last_commit_ts_{0};

  /** Catalog 指针 */
  Catalog *catalog_;

  std::atomic<txn_id_t> next_txn_id_{TXN_START_ID};

 private:
  auto VerifyTxn(Transaction *txn) -> bool;
};

/**
 * @brief 原子地更新 TableHeap 中的 Tuple 及其对应的 UndoLink。
 */
auto UpdateTupleAndUndoLink(
    TransactionManager *txn_mgr, RID rid, std::optional<UndoLink> undo_link, TableHeap *table_heap, Transaction *txn,
    const TupleMeta &meta, const Tuple &tuple,
    std::function<bool(const TupleMeta &meta, const Tuple &tuple, RID rid, std::optional<UndoLink>)> &&check = nullptr)
    -> bool;

/**
 * @brief 原子地获取 TableHeap 中的 Tuple 及其对应的 UndoLink。
 */
auto GetTupleAndUndoLink(TransactionManager *txn_mgr, TableHeap *table_heap, RID rid)
    -> std::tuple<TupleMeta, Tuple, std::optional<UndoLink>>;

}  // namespace bustub
