//===----------------------------------------------------------------------===//
//
//                         BusTub
//
// update_executor.cpp
//
// Identification: src/execution/update_executor.cpp
//
// Copyright (c) 2015-2021, Carnegie Mellon University Database Group
//
//===----------------------------------------------------------------------===//
#include <memory>
#include <optional>
#include <vector>

#include "execution/executors/update_executor.h"

namespace bustub {

UpdateExecutor::UpdateExecutor(ExecutorContext *exec_ctx, const UpdatePlanNode *plan,
                               std::unique_ptr<AbstractExecutor> &&child_executor)
    : AbstractExecutor(exec_ctx) ,plan_(plan),child_executor_(std::move(child_executor)){
  // As of Fall 2022, you DON'T need to implement update executor to have perfect score in project 3 / project 4.
}

void UpdateExecutor::Init() {
  child_executor_->Init();

  table_info_=exec_ctx_->GetCatalog()->GetTable(plan_->GetTableOid());
  tableHeap_=table_info_->table_.get();

  is_called_=false;
}

auto UpdateExecutor::Next(Tuple *tuple, RID *rid) -> bool {
  if(is_called_)  return false;
  
  //child里得到的旧tuple一个个通过plan_里的target_expressions_计算得到新tuple，同时还得到旧的RID
  //如果tableHeap_里有旧的RID就先把旧tuple标记为is_deleted_，再插入新tuple，tableHeap_返回得到新的RID
  //统计更新行数返回

  Tuple oldTuple;
  RID oldRID;
  int32_t cnt=0;

  while(child_executor_->Next(&oldTuple,&oldRID)){
    //用旧tuple生成新tuple
    std::vector<Value> v;
  
    for(const auto &expr:plan_->target_expressions_){
      v.emplace_back(expr->Evaluate(&oldTuple,table_info_->schema_));
    }

    Tuple newTuple{v,&table_info_->schema_};
    
    //更新旧tuple的meta
    auto oldMeta=tableHeap_->GetTupleMeta(oldRID);
    oldMeta.is_deleted_=true;
    tableHeap_->UpdateTupleMeta(oldMeta,oldRID);

    //插入新tuple
    TupleMeta newMeta{0,false};
    std::optional<RID> newRid=tableHeap_->InsertTuple(newMeta,newTuple,exec_ctx_->GetLockManager(),exec_ctx_->GetTransaction(),table_info_->oid_);
    if(newRid.has_value()){
      ++cnt;
    }
  }

  is_called_=true;
  std::vector<Value> vet{Value{TypeId::INTEGER,cnt}};
  *tuple=Tuple{vet,&GetOutputSchema()};
  return true;
}

}  // namespace bustub
