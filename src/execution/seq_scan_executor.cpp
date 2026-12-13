//===----------------------------------------------------------------------===//
//
//                         BusTub
//
// seq_scan_executor.cpp
//
// Identification: src/execution/seq_scan_executor.cpp
//
// Copyright (c) 2015-2025, Carnegie Mellon University Database Group
//
//===----------------------------------------------------------------------===//

#include "execution/executors/seq_scan_executor.h"
#include "common/macros.h"
#include "concurrency/transaction_manager.h"
#include "execution/execution_common.h"

namespace bustub {

/**
 * 构造一个新的 SeqScanExecutor 实例。
 * @param exec_ctx 执行器上下文（ExecutorContext）
 * @param plan 待执行的顺序扫描计划节点
 */
SeqScanExecutor::SeqScanExecutor(ExecutorContext *exec_ctx, const SeqScanPlanNode *plan)
    : AbstractExecutor(exec_ctx), plan_(plan) {}

/** 初始化顺序扫描 */
void SeqScanExecutor::Init() {
  // 拿到系统目录（存放所有表和索引的元信息）
  auto *catalog = exec_ctx_->GetCatalog();
  // 从执行计划中取出要扫描的表编号
  auto table_oid = plan_->GetTableOid();
  // 用表编号查出对应的表信息（包含表结构和底层 TableHeap）
  table_info_ = catalog->GetTable(table_oid);
  // 记录本次扫描的过滤谓词，供 SERIALIZABLE 隔离级别在提交时做 OCC 后向校验
  exec_ctx_->GetTransaction()->AppendScanPredicate(table_oid, plan_->filter_predicate_);
  // 创建指向表头的 Eager 迭代器（固定扫描终点，避免扫到扫描期间新插入的行）
  iter_.emplace(table_info_->table_->MakeEagerIterator());
}

/**
 * 从顺序扫描中产出下一批 Tuple。
 * @param[out] tuple_batch 本次扫描产出的下一批 Tuple
 * @param[out] rid_batch 本次扫描产出的下一批 RID
 * @param batch_size 本批最多包含的 Tuple 数量（默认 BUSTUB_BATCH_SIZE）
 * @return 如果产出了 Tuple 返回 `true`，如果没有更多 Tuple 返回 `false`
 */
auto SeqScanExecutor::Next(std::vector<bustub::Tuple> *tuple_batch, std::vector<bustub::RID> *rid_batch,
                           size_t batch_size) -> bool {
  tuple_batch->clear();
  rid_batch->clear();

  auto *txn = exec_ctx_->GetTransaction();
  auto *txn_mgr = exec_ctx_->GetTransactionManager();
  auto *table_heap = table_info_->table_.get();

  while (!iter_->IsEnd() && tuple_batch->size() < batch_size) {
    auto rid = iter_->GetRID();
    ++(*iter_);

    // 1. 原子读取 TableHeap 中的最新数据及首条版本指针
    auto [meta, tuple, undo_link] = GetTupleAndUndoLink(txn_mgr, table_heap, rid);

    // 2. 沿版本指针收集需要回滚的版本内容（若当前快照时间点该行不存在则返回 nullopt）
    auto undo_logs = CollectUndoLogs(rid, meta, tuple, undo_link, txn, txn_mgr);
    if (!undo_logs.has_value()) {
      continue;
    }

    // 3. 将版本内容应用到最新数据，还原该事务可见的历史数据（若为已删除状态则返回 nullopt）
    auto reconstructed = ReconstructTuple(&GetOutputSchema(), tuple, meta, *undo_logs);
    if (!reconstructed.has_value()) {
      continue;
    }

    // 4. 如果执行计划带有下推的过滤条件（WHERE），不满足则跳过
    if (plan_->filter_predicate_ != nullptr) {
      auto value = plan_->filter_predicate_->Evaluate(&(*reconstructed), GetOutputSchema());
      if (value.IsNull() || !value.GetAs<bool>()) {
        continue;
      }
    }

    tuple_batch->push_back(std::move(*reconstructed));
    rid_batch->push_back(rid);
  }

  return !tuple_batch->empty();
}

}  // namespace bustub
