#include "list_rule.h"

#include "mantisbase/core/models/entity_query.h"
#include "mantisbase/core/exceptions.h"
#include "mantisbase/core/models/entity_schema_field.h"
#include "mantisbase/mantisbase.h"
#include "mantisbase/utils/field_crypto.h"
#include "mantisbase/utils/soci_wrappers.h"
#include "mantisbase/utils/utils.h"

// mbs internals: the public API does not expose the syntax tree.
#include "evaluator.hpp"
#include "parser.hpp"

#include <cmath>
#include <format>
#include <vector>

namespace mb {
    namespace {
        using mbs::ast::BinOp;
        using mbs::ast::UnOp;
        using Node = mbs::ast::Expr;
        using Kind = Node::Kind;
        using Segment = mbs::ast::Segment;

        const std::string kTrue = "1 = 1";
        const std::string kFalse = "0 = 1";
        constexpr std::size_t kMaxListValues = 100;

        struct Unsupported : std::runtime_error {
            using std::runtime_error::runtime_error;
        };

        // SQL for "evaluates to true" and "evaluates to false". Neither ever yields
        // NULL. A row where evaluation would fail matches neither side.
        struct Pred {
            std::string yes;
            std::string no;
            bool total = true; // Exactly one side holds for every row.
        };

        Pred constant(const bool value) {
            return value ? Pred{kTrue, kFalse} : Pred{kFalse, kTrue};
        }

        Pred failed() { return {kFalse, kFalse, false}; }

        std::string both(const std::string &a, const std::string &b) {
            if (a == kFalse || b == kFalse) return kFalse;
            if (a == kTrue) return b;
            if (b == kTrue) return a;
            return "(" + a + " AND " + b + ")";
        }

        std::string either(const std::string &a, const std::string &b) {
            if (a == kTrue || b == kTrue) return kTrue;
            if (a == kFalse) return b;
            if (b == kFalse) return a;
            return "(" + a + " OR " + b + ")";
        }

        Pred negate(Pred p) {
            std::swap(p.yes, p.no);
            return p;
        }

        // The right side only counts when the left side did not decide or fail.
        Pred conjunction(const Pred &a, const Pred &b) {
            return {
                both(a.yes, b.yes),
                either(a.no, a.total ? b.no : both(a.yes, b.no)),
                a.total && b.total
            };
        }

        Pred disjunction(const Pred &a, const Pred &b) {
            return negate(conjunction(negate(a), negate(b)));
        }

        bool readsRecord(const Node &e) {
            if (e.kind == Kind::ContextVar && e.name == "record") return true;
            for (const auto &kid: e.kids)
                if (kid && readsRecord(*kid)) return true;
            for (const auto &key: e.key_exprs)
                if (key && readsRecord(*key)) return true;
            for (const auto &segment: e.segments)
                for (const auto &arg: segment.args)
                    if (arg && readsRecord(*arg)) return true;
            return false;
        }

        bool isNullLiteral(const Node &e) { return e.kind == Kind::Literal && e.literal.is_null(); }

        const mbs::Program &program() {
            // Same options as the engine behind Expr.
            static const mbs::Program instance = [] {
                mbs::Program p;
                p.options.strict = true;
                p.options.disabled.insert("string_repeat");
                return p;
            }();
            return instance;
        }

        class Compiler {
        public:
            // Without vars only the structure is checked.
            Compiler(const ListRuleFields &fields, const json *vars, soci::values *binds)
                : m_fields(fields), m_vars(vars), m_binds(binds) {}

            Pred compile(const std::string &source) {
                if (source.size() > program().options.max_source_length)
                    throw Unsupported("expression is too long");
                const auto root = mbs::parse(source, program().options);
                mbs::resolve(*root, program());
                return predicate(*root);
            }

        private:
            struct Field {
                json def;
                std::string type;
                std::string column;
            };

            const ListRuleFields &m_fields;
            const json *m_vars;
            soci::values *m_binds;
            int m_counter = 0;

            // Value of an expression that does not read the record; nullopt when it fails.
            std::optional<json> value(const Node &e) const {
                if (!m_vars) return json(nullptr);
                try {
                    mbs::EvalInput input;
                    input.context = m_vars;
                    return mbs::evaluate(e, input, program());
                } catch (const std::exception &) {
                    return std::nullopt;
                }
            }

            Field field(const Node &e) const {
                if (e.kind != Kind::Chain || e.kids[0]->kind != Kind::ContextVar || e.segments.size() != 1)
                    throw Unsupported("compare a single field such as `@record.owner_id`");

                const auto &segment = e.segments.front();
                std::string name;
                if (segment.kind == Segment::Kind::Member) {
                    name = segment.name;
                } else if (segment.kind == Segment::Kind::Index && segment.args[0]->kind == Kind::Literal &&
                           segment.args[0]->literal.is_string()) {
                    name = segment.args[0]->literal.get<std::string>();
                } else {
                    throw Unsupported("methods on `@record` fields are not supported");
                }

                const auto def = m_fields(name);
                if (!def.has_value())
                    throw Unsupported(std::format("unknown field `{}`", name));
                if (MbEntity::fieldIsHidden(*def) || isSecretField(*def))
                    throw Unsupported(std::format("field `{}` is hidden", name));

                const auto type = def->value("type", std::string{"string"});
                const bool scalar = type == "string" || type == "int" || type == "double" || type == "bool" ||
                                    type == "date" || type == "any" ||
                                    (type == "file" && !MbEntitySchemaField::allowsMultipleFiles(*def));
                if (!scalar)
                    throw Unsupported(std::format("field `{}` of type `{}` is not supported", name, type));
                return {*def, type, sqlIdentifier(name)};
            }

            static void requireComparable(const Field &f) {
                if (f.type == "date")
                    throw Unsupported("date fields can only be compared with `null`");
            }

            // Binds a value, or returns nullopt when the types can never be equal.
            std::optional<std::string> bind(const Field &f, json v) {
                if (f.type == "bool") {
                    if (!v.is_boolean()) return std::nullopt;
                } else if (f.type == "int") {
                    if (v.is_number_float()) {
                        const auto number = v.get<double>();
                        if (std::trunc(number) != number || std::abs(number) > 9007199254740992.0)
                            return std::nullopt;
                        v = static_cast<long long>(number);
                    }
                    if (!v.is_number()) return std::nullopt;
                } else if (f.type == "double") {
                    if (!v.is_number()) return std::nullopt;
                } else if (!v.is_string()) {
                    return std::nullopt;
                }

                const auto name = "r" + std::to_string(m_counter);
                try {
                    bindQueryValue(*m_binds, name, v, f.def);
                } catch (const std::exception &) {
                    return std::nullopt; // Out of range for the column.
                }
                ++m_counter;
                return ":" + name;
            }

            static Pred isNull(const Field &f) {
                return {f.column + " IS NULL", f.column + " IS NOT NULL"};
            }

            Pred equals(const Node &e) {
                const bool left = readsRecord(*e.kids[0]);
                if (left && readsRecord(*e.kids[1]))
                    throw Unsupported("comparing two `@record` fields is not supported");
                const auto f = field(*e.kids[left ? 0 : 1]);
                const Node &other = *e.kids[left ? 1 : 0];

                const bool equal = e.bin() == BinOp::Eq;
                if (isNullLiteral(other))
                    return equal ? isNull(f) : negate(isNull(f));

                requireComparable(f);
                if (!m_vars) return constant(true);
                const auto v = value(other);
                if (!v.has_value()) return failed();
                // Two missing values are neither equal nor different.
                if (v->is_null())
                    return equal ? constant(false) : negate(isNull(f));

                const auto bound = bind(f, *v);
                const auto same = bound.has_value()
                                      ? Pred{
                                          "(" + f.column + " IS NOT NULL AND " + f.column + " = " + *bound + ")",
                                          "(" + f.column + " IS NULL OR " + f.column + " <> " + *bound + ")"
                                      }
                                      : constant(false);
                return equal ? same : negate(same);
            }

            Pred contains(const Node &e) {
                if (readsRecord(*e.kids[1]))
                    throw Unsupported("`in` needs a list that does not read `@record`");
                const auto f = field(*e.kids[0]);
                requireComparable(f);
                if (!m_vars) return constant(true);

                const auto list = value(*e.kids[1]);
                if (!list.has_value() || !list->is_array()) return failed();
                if (list->size() > kMaxListValues)
                    throw Unsupported(std::format("`in` exceeds {} values", kMaxListValues));

                bool has_null = false;
                std::string names;
                for (const auto &item: *list) {
                    if (item.is_null()) {
                        has_null = true;
                        continue;
                    }
                    if (const auto bound = bind(f, item))
                        names += (names.empty() ? "" : ", ") + *bound;
                }

                Pred found = names.empty()
                                 ? constant(false)
                                 : Pred{
                                     "(" + f.column + " IS NOT NULL AND " + f.column + " IN (" + names + "))",
                                     "(" + f.column + " IS NULL OR " + f.column + " NOT IN (" + names + "))"
                                 };
                if (has_null) {
                    // A missing value in the list never grants access to rows without one.
                    found.no = both(f.column + " IS NOT NULL", found.no);
                    found.total = false;
                }
                return e.bin() == BinOp::In ? found : negate(found);
            }

            Pred predicate(const Node &e) {
                if (!readsRecord(e)) {
                    const auto v = value(e);
                    return v.has_value() ? constant(mbs::json_truthy(*v)) : failed();
                }

                switch (e.kind) {
                    case Kind::Unary:
                        if (e.un() == UnOp::Not) return negate(predicate(*e.kids[0]));
                        break;
                    case Kind::Binary:
                        switch (e.bin()) {
                            case BinOp::And: {
                                const auto left = predicate(*e.kids[0]);
                                return conjunction(left, predicate(*e.kids[1]));
                            }
                            case BinOp::Or: {
                                const auto left = predicate(*e.kids[0]);
                                return disjunction(left, predicate(*e.kids[1]));
                            }
                            case BinOp::Eq:
                            case BinOp::Ne:
                                return equals(e);
                            case BinOp::In:
                            case BinOp::NotIn:
                                return contains(e);
                            default:
                                break;
                        }
                        break;
                    case Kind::Chain: {
                        const auto f = field(e);
                        if (f.type != "bool" && f.type != "any")
                            throw Unsupported("only boolean fields can be used without a comparison");
                        if (!m_vars) return constant(true);
                        const auto bound = bind(f, true);
                        if (!bound.has_value()) return constant(false);
                        return {
                            "(" + f.column + " IS NOT NULL AND " + f.column + " = " + *bound + ")",
                            "(" + f.column + " IS NULL OR " + f.column + " <> " + *bound + ")"
                        };
                    }
                    default:
                        break;
                }
                throw Unsupported("use only `==`, `!=`, `in`, `not in`, `&&`, `||` and `!` with `@record`");
            }
        };
    } // namespace

    std::optional<std::string> validateListExpr(const std::string &expr, const ListRuleFields &fields) {
        try {
            (void) Compiler(fields, nullptr, nullptr).compile(expr);
            return std::nullopt;
        } catch (const std::exception &e) {
            return std::format("cannot filter rows: {}", e.what());
        }
    }

    ListRuleSql buildListRuleWhere(const MbEntity &entity, const std::string &expr, const json &vars,
                                   soci::values &binds) {
        const ListRuleFields fields = [&entity](const std::string &name) { return entity.queryField(name); };
        try {
            auto pred = Compiler(fields, &vars, &binds).compile(expr);
            const bool never = pred.yes == kFalse;
            return {std::move(pred.yes), never};
        } catch (const std::exception &e) {
            entity.mbApp().logger().warn("Access", "List Rule Error",
                                         std::format("List rule of `{}` cannot filter rows: {}", entity.name(),
                                                     e.what()));
            throw MbException(403, "Access denied!");
        }
    }

    MbAccessEvalResult evaluateListAccess(const MbEntity &entity, const MbAccessRule &rule,
                                          const MbAccessEvalContext &ctx) {
        if (isAdminAuth(ctx.auth) || !ruleReadsRecord(rule))
            return evaluateAccessRule(rule, ctx);

        const auto vars = ctx.req != nullptr
                              ? buildAccessExprVars(*ctx.req, ctx.auth)
                              : buildAccessExprVars(ctx.auth, "", 0, "", 0);
        try {
            soci::values binds;
            const SociValuesCleaner cleaner(binds);
            if (!buildListRuleWhere(entity, rule.expr(), vars, binds).never)
                return MbAccessEvalResult::Allow;
        } catch (const MbException &) {
        }
        return deniedResult(ctx.auth);
    }
} // namespace mb
