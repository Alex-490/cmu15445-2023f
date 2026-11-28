//===----------------------------------------------------------------------===//
//
//                         BusTub
//
// delete_executor.cpp
//
// Identification: src/execution/delete_executor.cpp
//
// Copyright (c) 2015-2021, Carnegie Mellon University Database Group
//
//===----------------------------------------------------------------------===//

#include <memory>

#include "execution/executors/delete_executor.h"

namespace bustub {

DeleteExecutor::DeleteExecutor(ExecutorContext *exec_ctx, const DeletePlanNode *plan,
                               std::unique_ptr<AbstractExecutor> &&child_executor)
    : AbstractExecutor(exec_ctx) ,plan_(plan),child_executor_(std::move(child_executor)){}

void DeleteExecutor::Init() {
    child_executor_->Init();
    is_called_=false;
    auto tableInfo=exec_ctx_->GetCatalog()->GetTable(plan_->GetTableOid());
    tableHeap_=tableInfo->table_.get();
}

auto DeleteExecutor::Next(Tuple *tuple, RID *rid) -> bool {
    if(is_called_)  return false;

    //从child里面获取目标RID，将tableheap里面对应tuple的meta里的is_deleted_改为true
    RID oldRid;
    Tuple oldTuple;
    int32_t cnt=0;

    while(child_executor_->Next(&oldTuple,&oldRid)){
        auto oldMeta=tableHeap_->GetTupleMeta(oldRid);
        oldMeta.is_deleted_=true;
        tableHeap_->UpdateTupleMeta(oldMeta,oldRid);

        ++cnt;
    }

    is_called_=true;
    std::vector<Value> vet{Value{TypeId::INTEGER,cnt}};
    *tuple=Tuple{vet,&GetOutputSchema()};
    return true;
}

}  // namespace bustub
