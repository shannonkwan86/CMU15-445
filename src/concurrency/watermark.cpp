//===----------------------------------------------------------------------===//
//
//                         BusTub
//
// watermark.cpp
//
// Identification: src/concurrency/watermark.cpp
//
// Copyright (c) 2015-2025, Carnegie Mellon University Database Group
//
//===----------------------------------------------------------------------===//

#include "concurrency/watermark.h"
#include <exception>
#include "common/exception.h"

namespace bustub {

auto Watermark::AddTxn(timestamp_t read_ts) -> void {
  if (read_ts < commit_ts_) {
    throw Exception("read ts < commit ts");
  }

  auto &count = current_reads_[read_ts];
  if (count == 0) {
    ordered_reads_.insert(read_ts);
  }
  ++count;
  watermark_ = *ordered_reads_.begin();
}

auto Watermark::RemoveTxn(timestamp_t read_ts) -> void {
  auto iter = current_reads_.find(read_ts);
  if (iter == current_reads_.end()) {
    return;
  }
  if (--iter->second == 0) {
    current_reads_.erase(iter);
    ordered_reads_.erase(read_ts);
  }
  if (ordered_reads_.empty()) {
    watermark_ = commit_ts_;
  } else {
    watermark_ = *ordered_reads_.begin();
  }
}

}  // namespace bustub
