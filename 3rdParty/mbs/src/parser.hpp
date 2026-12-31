#pragma once

#include "ast.hpp"
#include "lexer.hpp"

namespace mbs {

inline constexpr std::size_t kHardMaxDepth = 512;

std::size_t effective_depth(const Options& options);

ast::ExprPtr parse(std::string_view source, const Options& options);

}  // namespace mbs
