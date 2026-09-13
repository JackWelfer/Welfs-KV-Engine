#pragma once
#include <WelfKV/table.h>

template<std::size_t KeySize, std::size_t ValueSize, typename BucketType, typename HashFn>
using LinearProbe_Insert = linear_probing_table<KeySize, ValueSize, BucketType, HashFn>;
