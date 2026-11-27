//===----------------------------------------------------------------------===//
//
//                         BusTub
//
// update_executor.cpp
//
// Identification: src/execution/update_executor.cpp
//
// Copyright (c) 2015-2025, Carnegie Mellon University Database Group
//
//===----------------------------------------------------------------------===//

#include <memory>
#include "common/exception.h"
#include "common/macros.h"
#include "concurrency/transaction.h"
#include "execution/execution_common.h"
#include "type/value_factory.h"

#include "execution/executors/update_executor.h"

namespace bustub {

/**
 * 构造一个新的 UpdateExecutor 实例。
 * @param exec_ctx 执行器上下文（ExecutorContext）
 * @param plan 待执行的更新计划节点
 * @param child_executor 为更新操作提供数据的子执行器
 */
UpdateExecutor::UpdateExecutor(ExecutorContext *exec_ctx, const UpdatePlanNode *plan,
                               std::unique_ptr<AbstractExecutor> &&child_executor)
    : AbstractExecutor(exec_ctx),
      plan_(plan),
      table_info_(exec_ctx->GetCatalog()->GetTable(plan->GetTableOid()).get()),
      child_executor_(std::move(child_executor)) {}

/** 初始化更新操作 */
void UpdateExecutor::Init() {
  child_executor_->Init();
  is_executed_ = false;
}

/**
 * 产出表中被更新的行数。
 * @param[out] tuple_batch 包含单个整数的 Tuple 批次，表示表中被更新的总行数
 * @param[out] rid_batch 更新操作产出的下一批 RID（忽略，不使用）
 * @param batch_size 本批最多包含的 Tuple 数量（默认 BUSTUB_BATCH_SIZE）
 * @return 如果产出了 Tuple 返回 `true`，如果没有更多 Tuple 返回 `false`
 *
 * NOTE: UpdateExecutor::Next() 不使用输出参数 `rid_batch`。
 * NOTE: UpdateExecutor::Next() 只会返回一次 `true` 并产出更新行数。
 */
auto UpdateExecutor::Next(std::vector<bustub::Tuple> *tuple_batch, std::vector<bustub::RID> *rid_batch,
                          size_t batch_size) -> bool {
  tuple_batch->clear();
  rid_batch->clear();

  if (is_executed_) {
    return false;
  }

  auto *txn = exec_ctx_->GetTransaction();
  auto *txn_mgr = exec_ctx_->GetTransactionManager();
  auto indexes = exec_ctx_->GetCatalog()->GetTableIndexes(table_info_->name_);

  // 1. Pipeline breaker：先把子执行器的输出全部缓冲到本地，再逐条写回
  //    否则边扫边改会让同一条语句反复命中自己刚写过的行（Halloween Problem）
  std::vector<Tuple> buffered_tuples;
  std::vector<RID> buffered_rids;
  std::vector<Tuple> child_tuples;
  std::vector<RID> child_rids;
  while (child_executor_->Next(&child_tuples, &child_rids, batch_size)) {
    buffered_tuples.insert(buffered_tuples.end(), child_tuples.begin(), child_tuples.end());
    buffered_rids.insert(buffered_rids.end(), child_rids.begin(), child_rids.end());
  }

  int32_t updated_count = 0;
  for (size_t i = 0; i < buffered_tuples.size(); ++i) {
    const auto &old_tuple = buffered_tuples[i];
    const auto &rid = buffered_rids[i];

    // 2. 按 SET 的表达式逐列求值，拼出更新后的新 Tuple
    std::vector<Value> new_values;
    new_values.reserve(plan_->target_expressions_.size());
    for (const auto &expr : plan_->target_expressions_) {
      new_values.push_back(expr->Evaluate(&old_tuple, child_executor_->GetOutputSchema()));
    }
    Tuple new_tuple{new_values, &table_info_->schema_};

    // 3. 以 MVCC 方式写回：冲突检查 → 生成/合并 UndoLog → 换临时时间戳 → 记写集合
    //    有写写冲突时本事务被标记为 TAINTED，抛异常让整条 SQL 语句失败
    if (!Modify(txn_mgr, txn, table_info_, rid, new_tuple)) {
      txn->SetTainted();
      throw ExecutionException("write-write conflict detected in update");
    }

    // 4. 同步索引：摘掉旧键，把指向同一个 RID 的新键插进去
    for (const auto &index_info : indexes) {
      auto old_key =
          old_tuple.KeyFromTuple(table_info_->schema_, index_info->key_schema_, index_info->index_->GetKeyAttrs());
      index_info->index_->DeleteEntry(old_key, rid, txn);

      auto new_key =
          new_tuple.KeyFromTuple(table_info_->schema_, index_info->key_schema_, index_info->index_->GetKeyAttrs());
      index_info->index_->InsertEntry(new_key, rid, txn);
    }
    ++updated_count;
  }

  tuple_batch->emplace_back(std::vector<Value>{ValueFactory::GetIntegerValue(updated_count)}, &GetOutputSchema());
  is_executed_ = true;
  return true;
}

}  // namespace bustub
