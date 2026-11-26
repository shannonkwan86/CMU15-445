//===----------------------------------------------------------------------===//
//
//                         BusTub
//
// execution_common.h
//
// Identification: src/include/execution/execution_common.h
//
// Copyright (c) 2015-2025, Carnegie Mellon University Database Group
//
//===----------------------------------------------------------------------===//

#pragma once

#include <string>
#include <utility>
#include <vector>

#include "binder/bound_order_by.h"
#include "catalog/catalog.h"
#include "catalog/schema.h"
#include "concurrency/transaction.h"
#include "storage/table/tuple.h"

namespace bustub {

/** SortKey 定义用于排序的一组列值 */
using SortKey = std::vector<Value>;
/** SortEntry 定义用于排序的 (SortKey, Tuple) 键值对 */
using SortEntry = std::pair<SortKey, Tuple>;

/** TupleComparator 提供针对 SortEntry 的比较函数 */
class TupleComparator {
 public:
  explicit TupleComparator(std::vector<OrderBy> order_bys);

  auto operator()(const SortEntry &entry_a, const SortEntry &entry_b) const -> bool;

 private:
  std::vector<OrderBy> order_bys_;
};

auto GenerateSortKey(const Tuple &tuple, const std::vector<OrderBy> &order_bys, const Schema &schema) -> SortKey;

/**
 * 以上是 P3 所需的全部内容。
 * 本文件其余部分属于 P4，做 P3 时可先忽略。
 */

auto ReconstructTuple(const Schema *schema, const Tuple &base_tuple, const TupleMeta &base_meta,
                      const std::vector<UndoLog> &undo_logs) -> std::optional<Tuple>;

auto CollectUndoLogs(RID rid, const TupleMeta &base_meta, const Tuple &base_tuple, std::optional<UndoLink> undo_link,
                     Transaction *txn, TransactionManager *txn_mgr) -> std::optional<std::vector<UndoLog>>;

auto GenerateNewUndoLog(const Schema *schema, const Tuple *base_tuple, const Tuple *target_tuple, timestamp_t ts,
                        UndoLink prev_version) -> UndoLog;

auto GenerateUpdatedUndoLog(const Schema *schema, const Tuple *base_tuple, const Tuple *target_tuple,
                            const UndoLog &log) -> UndoLog;

void TxnMgrDbg(const std::string &info, TransactionManager *txn_mgr, const TableInfo *table_info,
               TableHeap *table_heap);

// TODO(P4): 按需新增辅助函数……你很可能需要自己再定义一些函数。
//
// 为了帮你了解哪些逻辑可以在各 Executor 与 TransactionManager 之间复用，下面列出参考实现中定义过的辅助函数名。
// 推进实现的过程中你可以按自己的设计来组织：
// * WalkUndoLogs
// * Modify
// * IsWriteWriteConflict
// * GenerateNullTupleForSchema
// * GetUndoLogSchema
//
// 这里没有给出这些函数的签名，因为它们取决于你对系统其余部分的实现方式。你不需要照搬同一套辅助函数，
// 请按需抽象自己的公共函数，避免在各处重复编写相同代码。

}  // namespace bustub
