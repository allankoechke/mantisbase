#include <gtest/gtest.h>
#include "mantisbase/core/expr_evaluator.h"

TEST(ExprEval, EmptyExpression) {
    EXPECT_FALSE(mb::Expr::eval(""));

    mb::json v;
    EXPECT_FALSE(mb::Expr::eval("", v));
}

TEST(ExprEval, NullAuthContext) {
    mb::json v;
    v["auth"] = nullptr;
    
    EXPECT_FALSE(mb::Expr::eval("@auth.id == '123'", v));
    EXPECT_FALSE(mb::Expr::eval("@auth != null && @auth.id != null", v));
    EXPECT_FALSE(mb::Expr::eval("@auth != null && @auth.id == '123'", v));
    EXPECT_FALSE(mb::Expr::eval("@auth.id != null", v));
}

TEST(ExprEval, ValidAuthContext) {
    mb::json v;
    v["auth"] = {{"id", "123"}, {"entity", "users"}};
    
    EXPECT_TRUE(mb::Expr::eval("@auth.id == '123'", v));
    EXPECT_TRUE(mb::Expr::eval("@auth.id != null", v));
    EXPECT_TRUE(mb::Expr::eval("@auth.entity == 'users'", v));
    EXPECT_FALSE(mb::Expr::eval("@auth.id == '456'", v));
    EXPECT_FALSE(mb::Expr::eval("@auth.entity == 'admins'", v));
}

TEST(ExprEval, ComplexExpressions) {
    mb::json v;
    v["auth"] = {{"id", "123"}, {"entity", "users"}, {"type", "user"}};
    v["req"] = {{"body", {{"user_id", "123"}}}};
    
    EXPECT_TRUE(mb::Expr::eval("@auth.id == '123' && @auth.entity == 'users'", v));
    EXPECT_TRUE(mb::Expr::eval("@auth.id != null && @auth.entity != null", v));
    EXPECT_TRUE(mb::Expr::eval("@auth.id == @req.body.user_id", v));
    EXPECT_FALSE(mb::Expr::eval("@auth.id == '456' || @auth.entity == 'admins'", v));
}

TEST(ExprEval, RequestContext) {
    mb::json v;
    v["auth"] = {{"id", "123"}};
    v["req"] = {{"remoteAddr", "127.0.0.1"}, {"body", {{"title", "Test"}}}};
    
    EXPECT_TRUE(mb::Expr::eval("@req.remoteAddr == '127.0.0.1'", v));
    EXPECT_TRUE(mb::Expr::eval("@req.body.title == 'Test'", v));
    EXPECT_FALSE(mb::Expr::eval("@req.remoteAddr == '192.168.1.1'", v));
}

TEST(ExprEval, InvalidExpressions) {
    mb::json v;
    v["auth"] = {{"id", "123"}};
    
    // Invalid syntax should return false
    EXPECT_FALSE(mb::Expr::eval("@auth.id ===", v));
    EXPECT_FALSE(mb::Expr::eval("@auth.nonexistent.field", v));
    EXPECT_FALSE(mb::Expr::eval("invalid javascript syntax {", v));
}

TEST(ExprEval, StrictEvaluation) {
    mb::json v;
    v["auth"] = {{"id", nullptr}};
    v["req"] = {{"body", mb::json::object()}};

    EXPECT_FALSE(mb::Expr::eval("@auth.id == @req.body.owner", v));
    EXPECT_TRUE(mb::Expr::eval("@auth.id == null", v));
    EXPECT_FALSE(mb::Expr::eval("'truthy'", v));
    EXPECT_FALSE(mb::Expr::eval("('a' * 3) == 'aaa'", v));
}

TEST(ExprEval, CachedExpressions) {
    mb::json v;
    v["auth"] = {{"id", "123"}};
    for (int i = 0; i < 300; ++i)
        EXPECT_TRUE(mb::Expr::eval("@auth.id == '123' || " + std::to_string(i) + " < 0", v));
    EXPECT_TRUE(mb::Expr::eval("@auth.id == '123'", v));
    v["auth"]["id"] = "456";
    EXPECT_FALSE(mb::Expr::eval("@auth.id == '123'", v));
}

TEST(ExprEval, Validate) {
    EXPECT_FALSE(mb::Expr::validate("").has_value());
    EXPECT_FALSE(mb::Expr::validate("@auth.id == @req.body.anything").has_value());
    EXPECT_FALSE(mb::Expr::validate("@auth.user.role == 'editor'").has_value());
    EXPECT_TRUE(mb::Expr::validate("auth.id != null").has_value());
    EXPECT_TRUE(mb::Expr::validate("@auth.idd != null").has_value());
    EXPECT_TRUE(mb::Expr::validate("@record.id != null").has_value());
    EXPECT_FALSE(mb::Expr::validate("@record.id != null", true).has_value());
}

TEST(ExprEval, RepeatedEvalCompilesOnce) {
    const std::string expr = "@auth.id == 'cache-once-230'";
    mb::json vars{{"auth", {{"id", "cache-once-230"}}}};
    EXPECT_TRUE(mb::Expr::eval(expr, vars));
    const auto after_first = mb::Expr::compileCount();
    EXPECT_TRUE(mb::Expr::eval(expr, vars));
    EXPECT_EQ(mb::Expr::compileCount(), after_first);
}

TEST(ExprEval, Check) {
    const auto result = mb::Expr::check("'é' == @auth.idd", false,
                                        mb::json::array({{{"name", "count"}, {"type", "int"}}}),
                                        mb::json::array({"role"}));
    EXPECT_FALSE(result["valid"].get<bool>());
    ASSERT_FALSE(result["diagnostics"].empty());
    const auto &d = result["diagnostics"][0];
    EXPECT_EQ(d["code"], "unknown-field");
    EXPECT_EQ(d["start"], 13);
    EXPECT_EQ(d["end"], 16);
    EXPECT_EQ(result["schema"]["req"]["fields"]["body"]["fields"]["count"], "number");
    EXPECT_EQ(result["schema"]["auth"]["fields"]["user"]["fields"]["role"], "any");
    EXPECT_FALSE(result["schema"].contains("record"));
    EXPECT_TRUE(mb::Expr::check("@auth.id == @req.body.owner")["diagnostics"].empty());
}