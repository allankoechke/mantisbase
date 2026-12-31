---
title: Troubleshooting access rules
description: Find out why a request was denied or a rule failed.
group: concepts
order: 90
label: Troubleshooting rules
---

## Access Denied Errors

1. **Check authentication**: Verify the user is properly authenticated
2. **Check mode**: Ensure the mode matches your intended behavior
3. **Check expression**: For custom mode, verify the expression syntax
4. **Check user data**: Ensure `@auth.user` exists and has expected properties
5. **Check logs**: Look for `Rule expression failed` warnings in server logs

## Expression Errors

If saving a rule fails with **400**:
- Prefix context variables with `@`
- Use `==` and `!=` instead of `===` and `!==`
- Check method names and argument counts

If an expression fails to evaluate:
- Make sure the result is a boolean
- Guard values that may be missing
- Remember that `@req.body` is empty for `GET` and single-record `DELETE` requests, and that a `PATCH` body only holds the changed fields

## Common Mistakes

```
// Wrong: missing @ prefix
auth.id != null

// Right
@auth.id != null

// Wrong: the result is a string
@auth.user.email

// Right: the result is a boolean
@auth.user.email != null

// Wrong: also allows guests
@auth.entity != "guests"

// Right
@auth.entity == "users"
```
