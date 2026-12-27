let next = 0

/** Unique key for list items in the UI. Works on plain HTTP, where `crypto.randomUUID` is missing. */
export function localKey(): string {
  next += 1
  return `k${next}`
}
