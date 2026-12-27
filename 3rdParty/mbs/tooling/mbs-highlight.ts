// Dependency-free, error-tolerant tokenizer for highlighting mbs expressions.

export type MbsTokenKind =
  | 'variable'
  | 'field'
  | 'method'
  | 'function'
  | 'identifier'
  | 'string'
  | 'number'
  | 'keyword'
  | 'literal'
  | 'operator'
  | 'punctuation'
  | 'comment'
  | 'invalid'

export interface MbsToken {
  kind: MbsTokenKind
  start: number
  end: number
}

const isDigit = (c: string) => c >= '0' && c <= '9'
const isIdentStart = (c: string) => (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c === '_'
const isIdent = (c: string) => isIdentStart(c) || isDigit(c)
const isSpace = (c: string) => c === ' ' || c === '\t' || c === '\n' || c === '\r' || c === '\f' || c === '\v'

const twoChar = new Set(['==', '!=', '<=', '>=', '&&', '||', '??', '=>'])
const operators = '+-*/%^<>!?='
const punctuation = '()[]{},:.;'

export function tokenizeMbs(src: string): MbsToken[] {
  const out: MbsToken[] = []
  const interp: number[] = []
  let i = 0
  const at = (k: number) => (k < src.length ? src[k] : '')
  const push = (kind: MbsTokenKind, start: number) => out.push({ kind, start, end: i })
  const prevText = () => {
    for (let k = out.length - 1; k >= 0; k--) {
      if (out[k].kind !== 'comment') return src.slice(out[k].start, out[k].end)
    }
    return ''
  }
  const nextChar = (k: number) => {
    while (k < src.length && isSpace(src[k])) k++
    return at(k)
  }
  const nextWord = (k: number) => {
    while (k < src.length && isSpace(src[k])) k++
    const s = k
    while (k < src.length && isIdent(src[k])) k++
    return src.slice(s, k)
  }

  const templateText = (start: number) => {
    while (i < src.length) {
      const c = src[i]
      if (c === '\\') {
        i = Math.min(i + 2, src.length)
      } else if (c === '`') {
        i++
        push('string', start)
        return
      } else if (c === '$' && at(i + 1) === '{') {
        if (i > start) push('string', start)
        const s = i
        i += 2
        push('punctuation', s)
        interp.push(0)
        return
      } else {
        i++
      }
    }
    if (i > start) push('string', start)
  }

  while (i < src.length) {
    const c = src[i]
    const start = i
    if (isSpace(c)) {
      i++
    } else if (c === '/' && at(i + 1) === '/') {
      while (i < src.length && src[i] !== '\n') i++
      push('comment', start)
    } else if (c === '/' && at(i + 1) === '*') {
      const close = src.indexOf('*/', i + 2)
      i = close < 0 ? src.length : close + 2
      push('comment', start)
    } else if (isDigit(c) || (c === '.' && isDigit(at(i + 1)))) {
      while (isDigit(at(i))) i++
      if (at(i) === '.' && isDigit(at(i + 1))) {
        i++
        while (isDigit(at(i))) i++
      }
      if (at(i) === 'e' || at(i) === 'E') {
        let k = i + 1
        if (at(k) === '+' || at(k) === '-') k++
        if (isDigit(at(k))) {
          i = k
          while (isDigit(at(i))) i++
        }
      }
      push('number', start)
    } else if (c === '"' || c === "'") {
      i++
      while (i < src.length && src[i] !== c) i += src[i] === '\\' ? 2 : 1
      i = Math.min(i + 1, src.length)
      push('string', start)
    } else if (c === '`') {
      i++
      templateText(start)
    } else if (c === '@') {
      i++
      if (isIdentStart(at(i))) {
        while (isIdent(at(i))) i++
        push('variable', start)
      } else {
        push('invalid', start)
      }
    } else if (isIdentStart(c)) {
      const prev = prevText()
      while (isIdent(at(i))) i++
      const word = src.slice(start, i)
      const next = nextChar(i)
      if (prev === '.') push(next === '(' ? 'method' : 'field', start)
      else if (word === 'true' || word === 'false' || word === 'null') push('literal', start)
      else if (word === 'in' || (word === 'not' && nextWord(i) === 'in') || (word === 'let' && isIdentStart(next)))
        push('keyword', start)
      else if (next === '(') push('function', start)
      else if (next === ':' && (prev === '{' || prev === ',')) push('field', start)
      else push('identifier', start)
    } else if (twoChar.has(src.slice(i, i + 2))) {
      i += 2
      push('operator', start)
    } else if (c === '}' && interp.length > 0 && interp[interp.length - 1] === 0) {
      interp.pop()
      i++
      push('punctuation', start)
      templateText(i)
    } else if (operators.includes(c)) {
      i++
      push('operator', start)
    } else if (punctuation.includes(c)) {
      if (interp.length > 0) {
        if (c === '{') interp[interp.length - 1]++
        if (c === '}') interp[interp.length - 1]--
      }
      i++
      push('punctuation', start)
    } else {
      const code = src.charCodeAt(i)
      i += code >= 0xd800 && code <= 0xdbff && i + 1 < src.length ? 2 : 1
      push('invalid', start)
    }
  }
  return out
}
