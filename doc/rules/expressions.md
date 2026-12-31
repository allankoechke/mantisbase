---
title: Rule expressions
description: Write custom access rules with the expression language.
group: concepts
order: 70
label: Rule expressions
---

## Expression Evaluation

Custom rules use **mbs**, a small expression language. An expression is a single value computation with no assignments, loops or side effects. Context variables start with `@`.

### Authentication Context (`@auth`)

Contains information about the caller:

```
@auth.type         // "guest", "user", or "admin"
@auth.mode         // "none", "api", or "jwt"
@auth.auth_method  // "api_key", "jwt", or null for guests
@auth.id           // User's unique identifier (null for guests)
@auth.entity       // Entity table the user authenticated against (e.g., "users", "mb_admins")
@auth.token        // JWT token string (null for guests)
@auth.user         // Full user record from database (null if not found or guest)
```

**Example:**
```
// Check if the user is authenticated
@auth.id != null

// Access user fields
@auth.user.email_verified == true
@auth.user.role == "editor"
```

### Request Context (`@req`)

Contains data from the current HTTP request:

```
@req.remoteAddr    // Client IP address
@req.remotePort    // Client port
@req.localAddr     // Server IP address
@req.localPort     // Server port
@req.body          // Request body as a JSON object
```

`@req.body` holds the JSON body of `POST`, `PATCH` and `PUT` requests, or the form fields of a multipart request. On batch routes it holds the item being checked. For other requests it is an empty object. A `PATCH` body only contains the fields being changed; use `@record` for the stored values.

**Example:**
```
// Access request body fields on create
@req.body.author_id == @auth.id
@req.body.status in ["draft", "review"]
```

### Record Context (`@record`)

`@record` is the stored row. The `list`, `get`, `update` and `delete` rules may reference it; `add` rules may not, because no row exists yet.

```
@auth.id == @record.owner_id
```

- **`get`, `update`, `delete`**: the row is loaded before the rule runs. `update` rules see the values from before the change. If the row does not exist, signed-in users receive **404** and guests receive **401**.
- **`list`**: the rule filters the result. Callers only receive the rows it allows. See [List Rules](#list-rules).
- **Batch**: each item is checked against its own stored row. One denied item rejects the whole request.
- **Files**: `@record` is the record that owns the file. For `@scripts` files it is the file's catalog entry.

Hidden and password fields are not available on `@record`.

### List Rules

A `list` rule that reads `@record` is translated to a SQL condition and combined with the caller's `filter`, sorting and pagination. Only part of the expression language can be translated:

- `==`, `!=`, `in` and `not in` between one `@record` field and a value that does not read `@record`
- `&&`, `||` and `!`
- Boolean fields on their own, such as `@record.published`
- Any expression that does not read `@record`, such as `@auth.user.role == 'editor'`

```
@record.published || @record.owner_id == @auth.id
@record.team_id in @auth.user.teams
```

Ordering comparisons, methods on `@record` fields, comparisons between two `@record` fields, `let` bindings, and hidden, password, secret, JSON, list and multi-file fields are not supported. Date fields can only be compared with `null`. Saving a list rule that cannot be translated returns **400**.

A missing value never matches rows without an owner: for a guest, `@record.owner_id == @auth.id` matches nothing. When a rule cannot match any row for the caller, the request is denied instead of returning an empty list.

## Expression Language

### Validation

Saving a new or changed custom rule checks its expression. Syntax errors, unknown methods or functions, wrong argument counts, unknown context variables and unknown fields on `@auth` or `@req` are rejected with **400**. `@auth.user`, `@req.body` and `@record` accept any field name. Rules that are already stored keep loading, and an update only checks the rules it changes.

### Evaluation Semantics

- The result must be `true` or `false`. Any other result denies access.
- Type errors and invalid operations abort evaluation and deny access.
- Missing fields and fields read from `null` are `null`.
- `==` between two missing values is `false`. Comparing with the literal `null` still works.
- `!=` is `true` when only one side is missing, and `!` is `true` for a missing value.

### Supported Operations

- **Comparison**: `==`, `!=`, `<`, `<=`, `>`, `>=`, `in`, `not in`
- **Logical**: `&&`, `||`, `!`
- **Arithmetic**: `+`, `-`, `*`, `/`, `%`, `^`
- **Conditional**: `cond ? a : b`, `value ?? fallback`
- **Property access**: `@auth.user.email`, `@req.body["title"]`
- **Literals**: numbers, `'single'` and `"double"` quoted strings, `` `templates ${@auth.id}` ``, arrays and objects
- **Local bindings**: `let owner = @req.body.owner_id; owner == @auth.id`
- **Lambdas**: `@req.body.tags.all(tag => tag.size() < 20)`, only as arguments to collection methods
- **Comments**: `// line` and `/* block */`

### Built-in Methods

| Kind | Methods |
|------|---------|
| General | `type()`, `size()`, `len()`, `isEmpty()`, `has(x)`, `toString()`, `toNumber()`, `parseInt()` |
| Strings | `contains()`, `startsWith()`, `endsWith()`, `indexOf()`, `toLowerCase()`, `toUpperCase()`, `trim()`, `trimStart()`, `trimEnd()`, `replace()`, `replaceAll()`, `substring()`, `substr()`, `slice()`, `split()`, `padStart()`, `padEnd()`, `concat()`, `matches()`, `inCidr()` |
| Arrays | `any()`, `all()`, `filter()`, `map()`, `find()`, `count()`, `sum()`, `min()`, `max()`, `join()`, `concat()`, `slice()`, `indexOf()`, `first()`, `last()` |
| Objects | `keys()`, `values()` |
| Numbers | `abs()`, `floor()`, `ceil()`, `round()` |
| Dates | `parseDate()`, `formatDate()` |

`matches()` takes a glob pattern with `*` and `?`. Dates are epoch milliseconds.

Free functions include `now()`, `min()`, `max()`, `seconds(n)`, `minutes(n)`, `hours(n)`, `days(n)` and `weeks(n)`.

### Limits

Expressions may be up to 64 KiB and nest up to 256 levels. Each evaluation has memory and work budgets, and exceeding one denies access. String repetition with `*` is disabled. Compiled programs are cached by expression source; `@auth`, `@req`, and `@record` are still bound per evaluation.

### Common Patterns

```
// Check authentication
@auth.id != null

// Check a user property
@auth.user.email_verified == true

// Check the request body on create
@req.body.user_id == @auth.id

// Provide a fallback for missing values
(@req.body.priority ?? 0) <= 5

// Complex conditions
@auth.user.role == "editor" || (@auth.id == @req.body.owner_id && @auth.user.active == true)
```
