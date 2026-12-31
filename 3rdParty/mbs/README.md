# mbs-script

**mbs** is a small, embeddable expression language for C++ applications. You write a single expression as a string; the engine evaluates it against a JSON context and returns a JSON value. It is designed for access rules, filters, configuration rules and feature flags.

## Build

Requirements: CMake 3.16+, C++17 compiler.

```bash
cmake -B build -S .
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
./build/mbs-example
```

| Option | Default | Description |
|--------|---------|-------------|
| `MBS_BUILD_TESTING` | ON for top-level builds | Build tests and the example |
| `MBS_INSTALL` | ON for top-level builds | Generate install and export rules |
| `MBS_BUILD_FUZZER` | OFF | Build the libFuzzer target with Clang |

Consumers link `mbs::mbs`. An existing `nlohmann_json` target or installed package is reused.

## Language overview

An mbs script is one expression. Context fields are read with an `@` prefix. There are no assignments or loops; iteration is available through collection methods.

In the default mode, invalid operations such as type mismatches or division by zero produce `null`. In [strict mode](#strict-mode) they abort evaluation.

## Literals

| Literal | Example |
|---------|---------|
| Number | `42`, `-3.14`, `.5`, `2e2` |
| String | `"hello"`, `'world'` |
| Template | `` `Hello ${@user.name}` `` |
| Boolean | `true`, `false` |
| Null | `null` |
| Array | `[1, 2, "three",]` |
| Object | `{name: "Alice", "key": 1, [@k]: 2}` |

Integer literals are stored as 64-bit integers. Arithmetic between integers stays integral and falls back to floating point on overflow.

Strings support the escapes `\n`, `\t`, `\r`, `\b`, `\f`, `\\`, `\'`, `\"`, `\/`, `` \` ``, `\$` and `\uXXXX`. Other escapes are errors. String indices and lengths count Unicode code points.

Duplicate object keys are an error.

## Context variables

```
@pi            →  context["pi"]
@user.name     →  context["user"]["name"]
@map["key"]    →  bracket access
@missing       →  null
@missing.key   →  null
```

## Operators

From lowest to highest precedence:

| Operators | Notes |
|-----------|-------|
| `? :` | Ternary, right-associative |
| `??` | Null coalescing |
| `\|\|` | Short-circuit OR, returns `bool` |
| `&&` | Short-circuit AND, returns `bool` |
| `==` `!=` | Deep equality |
| `<` `<=` `>` `>=` `in` `not in` | Cannot be chained |
| `+` `-` | `+` also concatenates strings |
| `*` `/` `%` | `*` also repeats strings |
| `^` | Exponentiation, right-associative |
| `!` `-` | Unary |
| `.` `[ ]` `()` | Member, index, call |

`in` checks array membership or object keys. Comparisons work on two numbers or two strings.

`null`, `false`, `0`, `""`, `[]` and `{}` are falsy; everything else is truthy.

## Local bindings and lambdas

```
let total = @price * @qty; total > 100
@items.filter(item => item.active).map(item => item.name)
```

Locals are bare identifiers and cannot be redefined within their scope. Lambdas are only accepted as arguments to collection methods.

## Comments

`// line comments` and `/* block comments */`.

## Built-in methods

### General

| Method | Description |
|--------|-------------|
| `type()` | Type name |
| `size()`, `len()` | Length of a string, array or object |
| `isEmpty()` | Whether a string, array, object or null is empty |
| `has(x)` | Array membership or object key presence |
| `toString()` | Convert to a string |
| `toNumber()` | Convert a string, number or boolean to a number |
| `parseInt(radix?)` | Parse an integer |

### Strings

| Method | Description |
|--------|-------------|
| `contains(s)`, `startsWith(s)`, `endsWith(s)` | Substring checks |
| `indexOf(s)` | Index or `-1` |
| `toLowerCase()`, `toUpperCase()` | Unicode simple case mapping |
| `trim()`, `trimStart()`, `trimEnd()` | Remove whitespace |
| `replace(from, to)`, `replaceAll(from, to)` | Replace text |
| `substring(start, end?)` | JavaScript-style substring |
| `substr(start, length?)` | Substring by length |
| `slice(start, end?)` | Slice with negative indices |
| `split(sep)` | Split; an empty separator splits characters |
| `padStart(len, fill?)`, `padEnd(len, fill?)` | Padding |
| `concat(other)` | Concatenate |
| `matches(pattern)` | Glob match with `*` and `?` |
| `inCidr(cidr)` | Whether an IPv4 or IPv6 address is in a range |

### Arrays and objects

| Method | Description |
|--------|-------------|
| `any(x => ...)`, `all(x => ...)` | Predicate checks |
| `filter(x => ...)`, `map(x => ...)`, `find(x => ...)` | Select or transform |
| `count(x => ...?)` | Count items |
| `sum()`, `min()`, `max()` | Aggregates |
| `join(sep?)`, `concat(other)`, `slice(start, end?)` | Combine or cut |
| `indexOf(x)`, `first()`, `last()` | Lookup |
| `keys()`, `values()` | Object introspection |

### Numbers and dates

| Method | Description |
|--------|-------------|
| `abs()`, `floor()`, `ceil()`, `round()` | Math |
| `parseDate()` | ISO 8601 string to epoch milliseconds |
| `formatDate()` | Epoch milliseconds to ISO 8601 |

### Free functions

`now()`, `min(a, b, ...)`, `max(a, b, ...)`, `seconds(n)`, `minutes(n)`, `hours(n)`, `days(n)`, `weeks(n)`.

`abs`, `floor`, `ceil`, `round`, `toString`, `toNumber`, `parseInt`, `parseDate`, `formatDate`, `inCidr`, `size` and `type` can also be called as functions with the receiver as the first argument.

## Limits

| Limit | Default |
|-------|---------|
| Source length | 64 KiB |
| Nesting depth | 256 (hard maximum 512) |
| String size | 1 MiB |
| Memory per evaluation | 16 MiB |
| Work units per evaluation | 10,000,000 |

Exceeding a limit is an evaluation error. Limits are configured through `mbs::Options`. The optional `max_source_length` argument overrides the source limit; `0` keeps the default.

## C++ API

```cpp
#include <mbs/script.hpp>

nlohmann::json ctx = {{"pi", 3.14}};
mbs::TestResult t = mbs::test("@pi > 3");
mbs::EvalValueResult r = mbs::eval_val("@pi * 2", ctx);
mbs::EvalBoolResult b = mbs::eval_true("@pi > 3", ctx);
```

Errors carry a message, a `SourceLocation` and a `SourceSpan` of byte offsets.

### Script

```cpp
mbs::Options options;
options.strict = true;
options.disabled = {"string_repeat"};
mbs::Script script(options);

mbs::CompiledExpr expr = script.compile("@user.age >= 18");
auto ok = script.eval_true(expr, ctx);
```

| Member | Purpose |
|--------|---------|
| `compile`, `try_compile` | Parse and validate; `compile` throws `mbs::Error` |
| `test` | Validate without evaluating |
| `check` | Return diagnostics |
| `catalog` | List available methods and functions |
| `eval_val`, `eval_true` | Evaluate source or a compiled expression |
| `eval_traced` | Evaluate and record subexpression values |
| `register_function` | Add a custom method |
| `register_global` | Add a custom free function |

`CompiledExpr` exposes `source()` and `paths()`, the context paths it reads. It can only be evaluated by the `Script` that compiled it. A `Script` may be evaluated from several threads at once as long as no functions are registered concurrently.

### Strict mode

With `Options::strict`:

- type errors and invalid operations abort evaluation;
- `eval_true` requires a boolean result;
- `==` between two null values is false unless one side is the literal `null`.

### Custom functions

```cpp
mbs::FunctionSpec spec;
spec.min_args = spec.max_args = 1;
spec.receiver_type = "number";
spec.arg_types = {"number"};
spec.return_type = "number";
spec.doc = "Add a number";
script.register_function("plus", [](const nlohmann::json& self, const std::vector<nlohmann::json>& args) {
  return self.get<double>() + args[0].get<double>();
}, spec);

script.register_global("answer", [](const std::vector<nlohmann::json>&) { return 42; });
```

### Lazy context

```cpp
mbs::ContextResolver resolve = [](std::string_view name) -> std::optional<nlohmann::json> {
  if (name == "user") return load_user();
  return std::nullopt;
};
script.eval_val(expr, resolve);
```

### Diagnostics

```cpp
nlohmann::json schema = {
  {"auth", {{"fields", {{"id", "string"}, {"user", {{"type", "object"}, {"open", true}}}}}}},
  {"tags", {{"items", "string"}}},
};
for (const auto& d : script.check("@auth.idd == 'x'", schema)) {
  // d.severity, d.code, d.message, d.span, d.fix
}
```

A schema entry is a type name or an object with `type`, `fields`, `items`, `open` and `nullable`. Objects with `fields` reject unknown fields unless `open` is true. Context values are treated as nullable unless `"nullable": false` is set.

### SQL translation

```cpp
#include <mbs/sql.hpp>

mbs::SqlOptions sql;
sql.dialect = mbs::SqlDialect::Postgres;
sql.columns = {{"r.price", "price"}};
sql.params = {{"auth", {{"id", "u1"}}}};
auto q = mbs::to_sql("@r.price > 10", sql);
```

Supported constructs are comparisons, logic, arithmetic, `??`, ternaries, `in` with array literals and a few string methods. Values are always bound as parameters.

## Tooling

- [`tooling/mbs-highlight.ts`](tooling/mbs-highlight.ts): a tokenizer for syntax highlighting.
- [`tooling/mbs.tmLanguage.json`](tooling/mbs.tmLanguage.json): a TextMate grammar.

## License

MIT
