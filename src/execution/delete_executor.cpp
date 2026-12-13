//===----------------------------------------------------------------------===//
//
//                         BusTub
//
// delete_executor.cpp
//
// Identification: src/execution/delete_executor.cpp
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

#include "execution/executors/delete_executor.h"

namespace bustub {

/**
 * 构造一个新的 DeleteExecutor 实例。
 * @param exec_ctx 执行器上下文（ExecutorContext）
 * @param plan 待执行的删除计划节点
 * @param child_executor 为删除操作提供数据的子执行器
 */
DeleteExecutor::DeleteExecutor(ExecutorContext *exec_ctx, const DeletePlanNode *plan,
                               std::unique_ptr<AbstractExecutor> &&child_executor)
    : AbstractExecutor(exec_ctx), plan_(plan), child_executor_(std::move(child_executor)) {}

/** 初始化删除操作 */
void DeleteExecutor::Init() {
  child_executor_->Init();
  is_executed_ = false;
}

/**
 * 产出从表中删除的行数。
 * @param[out] tuple_batch 包含单个整数的 Tuple 批次，表示从表中删除的总行数
 * @param[out] rid_batch 删除操作产出的下一批 RID（忽略，不使用）
 * @param batch_size 本批最多包含的 Tuple 数量（默认 BUSTUB_BATCH_SIZE）
 * @return 如果产出了 Tuple 返回 `true`，如果没有更多 Tuple 返回 `false`
 *
 * NOTE: DeleteExecutor::Next() 不使用输出参数 `rid_batch`。
 * NOTE: DeleteExecutor::Next() 只会返回一次 `true` 并产出删除行数。
 */
auto DeleteExecutor::Next(std::vector<bustub::Tuple> *tuple_batch, std::vector<bustub::RID> *rid_batch,
                          size_t batch_size) -> bool {
  tuple_batch->clear();
  rid_batch->clear();

  if (is_executed_) {
    return false;
  }

  auto *catalog = exec_ctx_->GetCatalog();
  auto *txn = exec_ctx_->GetTransaction();
  auto *txn_mgr = exec_ctx_->GetTransactionManager();
  auto table_info = catalog->GetTable(plan_->GetTableOid());
  auto indexes = catalog->GetTableIndexes(table_info->name_);

  int32_t deleted_count = 0;
  std::vector<Tuple> child_tuples{};
  std::vector<RID> child_rids{};

  // 先读完输入，避免本语句的删除影响后续批次。
  std::vector<Tuple> buffered_tuples;
  std::vector<RID> buffered_rids;
  while (child_executor_->Next(&child_tuples, &child_rids, batch_size)) {
    for (auto &tuple : child_tuples) {
      buffered_tuples.push_back(std::move(tuple));
    }
    buffered_rids.insert(buffered_rids.end(), child_rids.begin(), child_rids.end());
  }

  for (size_t i = 0; i < buffered_tuples.size(); ++i) {
    const auto &tuple = buffered_tuples[i];
    const auto &rid = buffered_rids[i];

    // 1. 以 MVCC 方式逻辑删除：把旧值抄进 UndoLog，堆里打上删除标记并换成本事务临时时间戳
    if (!Modify(txn_mgr, txn, table_info.get(), rid, std::nullopt)) {
      txn->SetTainted();
      throw ExecutionException("write-write conflict detected in delete");
    }

    // 2. 主键索引永不删键（确保并发老事务仍能通过主键定位到该 RID 并回溯历史版本）；
    //    非主键的二级索引保留原有的删除逻辑以兼容 P3 测试。
    for (const auto &index_info : indexes) {
      if (index_info->is_primary_key_) {
        continue;
      }
      auto key = tuple.KeyFromTuple(table_info->schema_, index_info->key_schema_, index_info->index_->GetKeyAttrs());
      index_info->index_->DeleteEntry(key, rid, txn);
    }
    ++deleted_count;
  }

  tuple_batch->emplace_back(std::vector<Value>{ValueFactory::GetIntegerValue(deleted_count)}, &GetOutputSchema());
  is_executed_ = true;
  return true;
}

}  // namespace bustub
