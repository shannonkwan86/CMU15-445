//===----------------------------------------------------------------------===//
//
//                         BusTub
//
// execution_common.cpp
//
// Identification: src/execution/execution_common.cpp
//
// Copyright (c) 2015-2025, Carnegie Mellon University Database Group
//
//===----------------------------------------------------------------------===//

#include "execution/execution_common.h"

#include "catalog/catalog.h"
#include "common/macros.h"
#include "concurrency/transaction_manager.h"
#include "fmt/core.h"
#include "storage/table/table_heap.h"

namespace bustub {

TupleComparator::TupleComparator(std::vector<OrderBy> order_bys) : order_bys_(std::move(order_bys)) {}

/** TODO(P3): 实现比较方法 */
auto TupleComparator::operator()(const SortEntry &entry_a, const SortEntry &entry_b) const -> bool {
  for (size_t i = 0; i < order_bys_.size(); ++i) {
    const auto &[order_type, null_type, expr] = order_bys_[i];
    const auto &va = entry_a.first[i];
    const auto &vb = entry_b.first[i];

    const bool a_null = va.IsNull();
    const bool b_null = vb.IsNull();
    if (a_null && b_null) {
      continue;
    }
    if (a_null || b_null) {
      const bool nulls_first = (null_type == OrderByNullType::NULLS_FIRST) ||
                               (null_type == OrderByNullType::DEFAULT && order_type != OrderByType::DESC);
      return nulls_first ? a_null : b_null;
    }

    if (va.CompareEquals(vb) == CmpBool::CmpTrue) {
      continue;
    }
    if (order_type == OrderByType::DESC) {
      return va.CompareGreaterThan(vb) == CmpBool::CmpTrue;
    }
    return va.CompareLessThan(vb) == CmpBool::CmpTrue;
  }
  return false;
}

/**
 * 根据 ORDER BY 表达式为 Tuple 生成排序键（SortKey）。
 *
 * TODO(P3): 实现此方法。
 */
auto GenerateSortKey(const Tuple &tuple, const std::vector<OrderBy> &order_bys, const Schema &schema) -> SortKey {
  SortKey key;
  key.reserve(order_bys.size());
  for (const auto &[order_type, null_type, expr] : order_bys) {
    key.push_back(expr->Evaluate(&tuple, schema));
  }
  return key;
}

/**
 * 以上是 P3 所需的全部内容。
 * 本文件其余部分属于 P4，做 P3 时可先忽略。
 */

/**
 * @brief 从 base_tuple 出发，依次应用给定的 undo_logs 重建历史版本的 Tuple。
 * 无论时间戳如何，undo_logs 中的所有日志都会被依次应用。
 *
 * @param schema base_tuple 及返回 Tuple 的 Schema。
 * @param base_tuple 作为重建起点的基础 Tuple。
 * @param base_meta base_tuple 的元数据（TupleMeta）。
 * @param undo_logs 重建过程中需要应用的 UndoLog 列表，队首（front）最先应用。
 * @return 重建后的可选 Tuple；如果最终结果为已删除状态，返回 std::nullopt。
 */
auto ReconstructTuple(const Schema *schema, const Tuple &base_tuple, const TupleMeta &base_meta,
                      const std::vector<UndoLog> &undo_logs) -> std::optional<Tuple> {
  UNIMPLEMENTED("not implemented");
}

/**
 * @brief 收集足以按当前事务视角重建 Tuple 的 UndoLog 序列。
 *
 * @param rid 该 Tuple 的 RID。
 * @param base_meta base_tuple 的元数据（TupleMeta）。
 * @param base_tuple 基础 Tuple。
 * @param undo_link 指向最新一条 UndoLog 的链接。
 * @param txn 当前事务。
 * @param txn_mgr 事务管理器（TransactionManager）。
 * @return 传给 ReconstructTuple() 的可选 UndoLog 列表；如果该 Tuple 在该时间点尚不存在，返回 std::nullopt。
 */
auto CollectUndoLogs(RID rid, const TupleMeta &base_meta, const Tuple &base_tuple, std::optional<UndoLink> undo_link,
                     Transaction *txn, TransactionManager *txn_mgr) -> std::optional<std::vector<UndoLog>> {
  UNIMPLEMENTED("not implemented");
}

/**
 * @brief 当事务首次尝试修改某条 Tuple 时，生成一条新的 UndoLog。
 *
 * @param schema 表的 Schema。
 * @param base_tuple 更新前从 TableHeap 读取的基础 Tuple；如果原 Tuple 处于删除状态，则为 nullptr。
 * @param target_tuple 更新后的目标 Tuple；如果本次操作是删除，则为 nullptr。
 * @param ts 原 base_tuple 的时间戳。
 * @param prev_version 指向该 Tuple 原先最新一条 UndoLog 的链接。
 * @return 生成的新 UndoLog。
 */
auto GenerateNewUndoLog(const Schema *schema, const Tuple *base_tuple, const Tuple *target_tuple, timestamp_t ts,
                        UndoLink prev_version) -> UndoLog {
  UNIMPLEMENTED("not implemented");
}

/**
 * @brief 当该 Tuple 已被当前事务修改过一次时，生成更新后的 UndoLog 以替换原有那条。
 *
 * @param schema 表的 Schema。
 * @param base_tuple 本次更新前从 TableHeap 读取的基础 Tuple；如果当前处于删除状态，则为 nullptr。
 * @param target_tuple 本次更新后的目标 Tuple；如果本次操作是删除，则为 nullptr。
 * @param log 原有的 UndoLog。
 * @return 更新后的 UndoLog。
 */
auto GenerateUpdatedUndoLog(const Schema *schema, const Tuple *base_tuple, const Tuple *target_tuple,
                            const UndoLog &log) -> UndoLog {
  UNIMPLEMENTED("not implemented");
}

void TxnMgrDbg(const std::string &info, TransactionManager *txn_mgr, const TableInfo *table_info,
               TableHeap *table_heap) {
  // 日志打印一律输出到 stderr……
  fmt::println(stderr, "debug_hook: {}", info);

  fmt::println(
      stderr,
      "You see this line of text because you have not implemented `TxnMgrDbg`. You should do this once you have "
      "finished task 2. Implementing this helper function will save you a lot of time for debugging in later tasks.");

  // 建议将此函数实现为遍历 TableHeap 并打印版本链。参考实现的输出示例如下：
  //
  // debug_hook: before verify scan
  // RID=0/0 ts=txn8 tuple=(1, <NULL>, <NULL>)
  //   txn8@0 (2, _, _) ts=1
  // RID=0/1 ts=3 tuple=(3, <NULL>, <NULL>)
  //   txn5@0 <del> ts=2
  //   txn3@0 (4, <NULL>, <NULL>) ts=1
  // RID=0/2 ts=4 <del marker> tuple=(<NULL>, <NULL>, <NULL>)
  //   txn7@0 (5, <NULL>, <NULL>) ts=3
  // RID=0/3 ts=txn6 <del marker> tuple=(<NULL>, <NULL>, <NULL>)
  //   txn6@0 (6, <NULL>, <NULL>) ts=2
  //   txn3@1 (7, _, _) ts=1
}

}  // namespace bustub
