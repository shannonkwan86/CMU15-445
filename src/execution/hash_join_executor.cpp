//===----------------------------------------------------------------------===//
//
//                         BusTub
//
// hash_join_executor.cpp
//
// Identification: src/execution/hash_join_executor.cpp
//
// Copyright (c) 2015-2025, Carnegie Mellon University Database Group
//
//===----------------------------------------------------------------------===//

#include "execution/executors/hash_join_executor.h"

#include <algorithm>
#include <utility>
#include <vector>

#include "common/exception.h"
#include "common/macros.h"
#include "storage/page/intermediate_result_page.h"
#include "type/value_factory.h"

namespace bustub {

namespace {

auto HasNullKey(const HashJoinKey &join_key) -> bool {
  return std::any_of(join_key.keys_.begin(), join_key.keys_.end(), [](const Value &k) { return k.IsNull(); });
}

}  // namespace

/**
 * 构造一个新的 HashJoinExecutor 实例。
 * @param exec_ctx 执行器上下文（ExecutorContext）
 * @param plan 待执行的 HashJoin 计划节点
 * @param left_child 为连接左侧产出 Tuple 的子执行器
 * @param right_child 为连接右侧产出 Tuple 的子执行器
 */
HashJoinExecutor::HashJoinExecutor(ExecutorContext *exec_ctx, const HashJoinPlanNode *plan,
                                   std::unique_ptr<AbstractExecutor> &&left_child,
                                   std::unique_ptr<AbstractExecutor> &&right_child)
    : AbstractExecutor(exec_ctx),
      plan_(plan),
      left_child_(std::move(left_child)),
      right_child_(std::move(right_child)) {
  if (plan->GetJoinType() != JoinType::LEFT && plan->GetJoinType() != JoinType::INNER) {
    // 只需实现 LEFT JOIN 和 INNER JOIN
    throw bustub::NotImplementedException(fmt::format("join type {} not supported", plan->GetJoinType()));
  }
}

HashJoinExecutor::~HashJoinExecutor() { ClearPartitions(); }

auto HashJoinExecutor::MakeJoinKey(const Tuple &tuple, const Schema &schema,
                                   const std::vector<AbstractExpressionRef> &exprs) const -> HashJoinKey {
  std::vector<Value> keys;
  keys.reserve(exprs.size());
  for (const auto &expr : exprs) {
    keys.push_back(expr->Evaluate(&tuple, schema));
  }
  return {std::move(keys)};
}

auto HashJoinExecutor::MakeJoinedTuple(const Tuple &left_tuple, const Tuple *right_tuple) const -> Tuple {
  const auto &left_schema = left_child_->GetOutputSchema();
  const auto &right_schema = right_child_->GetOutputSchema();

  std::vector<Value> values;
  values.reserve(left_schema.GetColumnCount() + right_schema.GetColumnCount());
  for (uint32_t i = 0; i < left_schema.GetColumnCount(); ++i) {
    values.push_back(left_tuple.GetValue(&left_schema, i));
  }
  for (uint32_t i = 0; i < right_schema.GetColumnCount(); ++i) {
    if (right_tuple != nullptr) {
      values.push_back(right_tuple->GetValue(&right_schema, i));
    } else {
      values.push_back(ValueFactory::GetNullValueByType(right_schema.GetColumn(i).GetType()));
    }
  }
  return {std::move(values), &GetOutputSchema()};
}

void HashJoinExecutor::AppendToPartition(const Tuple &tuple, uint32_t page_budget, Partition *partition) {
  auto *bpm = exec_ctx_->GetBufferPoolManager();
  const auto bytes = sizeof(uint32_t) + IntermediateResultPage::TupleStorageBytes(tuple);
  if (bytes > IntermediateResultPage::PAYLOAD_SIZE) {
    throw ExecutionException("Hash join tuple exceeds IntermediateResultPage");
  }

  // 较宽的单行独占一页，其余构建页最多保存 4 KB 的 Tuple。
  const bool new_page = partition->pages_.empty() || partition->tail_bytes_ + bytes > page_budget;
  if (new_page) {
    partition->pages_.push_back(bpm->NewPage());
    partition->tail_bytes_ = 0;
  }
  auto guard = bpm->WritePage(partition->pages_.back());
  auto *page = guard.AsMut<IntermediateResultPage>();
  if (new_page) {
    page->Init();
  }
  const bool appended = page->Append(tuple);
  BUSTUB_ENSURE(appended, "Hash join partition page has insufficient reserved space");
  partition->tail_bytes_ += bytes;
}

void HashJoinExecutor::PartitionInput(AbstractExecutor *child, const std::vector<AbstractExpressionRef> &exprs,
                                      bool keep_nulls, uint32_t page_budget, Partitions *partitions) {
  const auto &schema = child->GetOutputSchema();
  std::vector<Tuple> tuples;
  std::vector<RID> rids;
  while (child->Next(&tuples, &rids, BUSTUB_BATCH_SIZE)) {
    for (const auto &tuple : tuples) {
      const auto key = MakeJoinKey(tuple, schema, exprs);
      const auto has_null = HasNullKey(key);
      if (!has_null || keep_nulls) {
        const auto partition = has_null ? 0 : std::hash<HashJoinKey>{}(key) % PARTITION_COUNT;
        AppendToPartition(tuple, page_budget, &(*partitions)[partition]);
      }
    }
  }
}

void HashJoinExecutor::LoadPage(page_id_t page_id, std::vector<Tuple> *tuples) const {
  auto guard = exec_ctx_->GetBufferPoolManager()->ReadPage(page_id);
  const auto *page = guard.As<IntermediateResultPage>();
  tuples->clear();
  tuples->reserve(page->GetNumTuples());
  for (uint32_t idx = 0; idx < page->GetNumTuples(); ++idx) {
    tuples->push_back(page->GetTuple(idx));
  }
}

void HashJoinExecutor::ClearPartition(Partition *partition) {
  auto *bpm = exec_ctx_->GetBufferPoolManager();
  for (const auto page_id : partition->pages_) {
    bpm->DeletePage(page_id);
  }
  partition->pages_.clear();
  partition->tail_bytes_ = 0;
}

void HashJoinExecutor::ClearPartitions() {
  for (size_t idx = 0; idx < PARTITION_COUNT; ++idx) {
    ClearPartition(&left_partitions_[idx]);
    ClearPartition(&right_partitions_[idx]);
  }
}

void HashJoinExecutor::Init() {
  ClearPartitions();
  matches_ = nullptr;
  ht_.clear();
  left_tuples_.clear();
  right_tuples_.clear();
  partition_idx_ = 0;
  left_page_idx_ = 0;

  try {
    left_child_->Init();
    PartitionInput(left_child_.get(), plan_->LeftJoinKeyExpressions(), plan_->GetJoinType() == JoinType::LEFT,
                   BUILD_PAGE_BUDGET, &left_partitions_);
    right_child_->Init();
    PartitionInput(right_child_.get(), plan_->RightJoinKeyExpressions(), false, IntermediateResultPage::PAYLOAD_SIZE,
                   &right_partitions_);
  } catch (...) {
    ClearPartitions();
    throw;
  }
}

auto HashJoinExecutor::LoadNextBuildPage() -> bool {
  while (partition_idx_ < PARTITION_COUNT) {
    const auto &left_pages = left_partitions_[partition_idx_].pages_;
    const auto &right_pages = right_partitions_[partition_idx_].pages_;
    if (left_page_idx_ == left_pages.size() || (right_pages.empty() && plan_->GetJoinType() == JoinType::INNER)) {
      ClearPartition(&left_partitions_[partition_idx_]);
      ClearPartition(&right_partitions_[partition_idx_]);
      ++partition_idx_;
      left_page_idx_ = 0;
      continue;
    }

    LoadPage(left_pages[left_page_idx_++], &left_tuples_);
    for (size_t idx = 0; idx < left_tuples_.size(); ++idx) {
      auto key = MakeJoinKey(left_tuples_[idx], left_child_->GetOutputSchema(), plan_->LeftJoinKeyExpressions());
      if (!HasNullKey(key)) {
        ht_[std::move(key)].push_back(idx);
      }
    }
    left_matched_.assign(left_tuples_.size(), false);
    unmatched_idx_ = 0;
    right_tuples_.clear();
    right_page_idx_ = 0;
    right_tuple_idx_ = 0;
    return true;
  }
  return false;
}

auto HashJoinExecutor::FindNextProbeMatch() -> bool {
  const auto &right_pages = right_partitions_[partition_idx_].pages_;
  while (!ht_.empty()) {
    if (right_tuple_idx_ == right_tuples_.size()) {
      if (right_page_idx_ == right_pages.size()) {
        break;
      }
      LoadPage(right_pages[right_page_idx_++], &right_tuples_);
      right_tuple_idx_ = 0;
    }
    const auto key =
        MakeJoinKey(right_tuples_[right_tuple_idx_], right_child_->GetOutputSchema(), plan_->RightJoinKeyExpressions());
    const auto it = ht_.find(key);
    if (it != ht_.end()) {
      matches_ = &it->second;
      match_idx_ = 0;
      return true;
    }
    ++right_tuple_idx_;
  }
  return false;
}

/**
 * 从哈希连接中产出下一批 Tuple。
 * @param[out] tuple_batch 哈希连接产出的下一批 Tuple
 * @param[out] rid_batch 哈希连接产出的下一批 RID
 * @param batch_size 本批最多包含的 Tuple 数量（默认 BUSTUB_BATCH_SIZE）
 * @return 如果产出了 Tuple 返回 `true`，如果没有更多 Tuple 返回 `false`
 */
auto HashJoinExecutor::Next(std::vector<bustub::Tuple> *tuple_batch, std::vector<bustub::RID> *rid_batch,
                            size_t batch_size) -> bool {
  tuple_batch->clear();
  rid_batch->clear();

  while (tuple_batch->size() < batch_size) {
    if (left_tuples_.empty() && !LoadNextBuildPage()) {
      break;
    }
    if (matches_ != nullptr || FindNextProbeMatch()) {
      const auto left_idx = (*matches_)[match_idx_++];
      tuple_batch->push_back(MakeJoinedTuple(left_tuples_[left_idx], &right_tuples_[right_tuple_idx_]));
      rid_batch->emplace_back();
      left_matched_[left_idx] = true;
      if (match_idx_ == matches_->size()) {
        matches_ = nullptr;
        ++right_tuple_idx_;
      }
      continue;
    }

    if (plan_->GetJoinType() == JoinType::LEFT) {
      while (unmatched_idx_ < left_tuples_.size() && tuple_batch->size() < batch_size) {
        const auto left_idx = unmatched_idx_++;
        if (!left_matched_[left_idx]) {
          tuple_batch->push_back(MakeJoinedTuple(left_tuples_[left_idx], nullptr));
          rid_batch->emplace_back();
        }
      }
      if (unmatched_idx_ < left_tuples_.size()) {
        break;
      }
    }
    ht_.clear();
    left_tuples_.clear();
  }

  return !tuple_batch->empty();
}

}  // namespace bustub
