import type { DocLang } from './apiDocs'

export type DocToken = { text: string; kind: string }

const KEYWORDS: Record<DocLang | 'json', Set<string>> = {
  js: new Set(['import', 'from', 'const', 'let', 'await', 'new', 'return', 'async', 'function']),
  python: new Set(['from', 'import', 'lambda', 'with', 'as', 'def', 'return']),
  go: new Set(['import', 'func', 'var', 'map', 'string', 'any', 'byte', 'return']),
  curl: new Set(['curl']),
  json: new Set(),
}
const LITERALS = new Set(['true', 'false', 'null', 'nil', 'True', 'False', 'None'])

const PATTERN =
  /(\/\/[^\n]*|#[^\n]*)|("(?:\\.|[^"\\\n])*"|'(?:\\.|[^'\\])*')|(\b\d+(?:\.\d+)?\b)|([A-Za-z_$][\w$]*)|(\s+)|([\s\S])/g

export function highlightDoc(code: string, lang: DocLang | 'json'): DocToken[] {
  const tokens: DocToken[] = []
  const push = (text: string, kind: string) => {
    const last = tokens.at(-1)
    if (last && last.kind === kind) last.text += text
    else tokens.push({ text, kind })
  }
  const hashComments = lang === 'python' || lang === 'curl'
  PATTERN.lastIndex = 0
  let match: RegExpExecArray | null
  while ((match = PATTERN.exec(code))) {
    const [text, comment, string, number, word] = match
    if (comment) {
      const isComment = lang !== 'json' && (comment.startsWith('#') ? hashComments : !hashComments)
      if (isComment) push(text, 'comment')
      else {
        push(text[0], '')
        PATTERN.lastIndex = match.index + 1
      }
    } else if (string) {
      const isKey = /^\s*:/.test(code.slice(PATTERN.lastIndex, PATTERN.lastIndex + 4))
      push(text, isKey ? 'field' : 'string')
    } else if (number) push(text, 'number')
    else if (word) {
      const next = code[PATTERN.lastIndex]
      if (KEYWORDS[lang].has(word)) push(text, 'keyword')
      else if (LITERALS.has(word)) push(text, 'literal')
      else if (next === '(' && lang !== 'curl') push(text, 'method')
      else if (next === ':' && code[PATTERN.lastIndex + 1] !== '=' && lang !== 'curl') push(text, 'field')
      else push(text, '')
    } else push(text, '')
  }
  return tokens
}
