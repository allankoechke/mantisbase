function escapeHtml(value: string): string {
  return value
    .replaceAll('&', '&amp;')
    .replaceAll('<', '&lt;')
    .replaceAll('>', '&gt;')
    .replaceAll('"', '&quot;')
}

function safeHref(href: string): string | null {
  try {
    const url = new URL(href)
    if (url.protocol === 'http:' || url.protocol === 'https:') return url.toString()
  } catch {
    return null
  }
  return null
}

function renderInline(value: string): string {
  return value
    .replace(/`([^`]+)`/g, '<code>$1</code>')
    .replace(/\*\*([^*]+)\*\*/g, '<strong>$1</strong>')
    .replace(/\*([^*]+)\*/g, '<em>$1</em>')
    .replace(/\[([^\]]+)\]\(([^)]+)\)/g, (_match, label: string, href: string) => {
      const safe = safeHref(href)
      return safe ? `<a href="${safe}" target="_blank" rel="noreferrer">${label}</a>` : label
    })
}

export function renderMarkdown(source: string): string {
  const escaped = escapeHtml(source.replaceAll('\r\n', '\n'))
  const blocks: string[] = []
  const withCode = escaped.replace(/```[\w-]*\n([\s\S]*?)```/g, (_match, code: string) => {
    const token = `%%CODE${blocks.length}%%`
    blocks.push(`<pre><code>${code.replace(/\n$/, '')}</code></pre>`)
    return token
  })

  const lines = withCode.split('\n')
  const html: string[] = []
  let list: string[] = []
  let listTag: 'ul' | 'ol' = 'ul'

  function flushList() {
    if (list.length === 0) return
    html.push(`<${listTag}>${list.map((item) => `<li>${renderInline(item)}</li>`).join('')}</${listTag}>`)
    list = []
  }

  for (const line of lines) {
    const heading = /^(#{1,3})\s+(.+)$/.exec(line)
    const unordered = /^[-*]\s+(.+)$/.exec(line)
    const ordered = /^\d+\.\s+(.+)$/.exec(line)
    const rule = /^(?:-{3,}|\*{3,})$/.test(line.trim())
    const quote = /^>\s?(.*)$/.exec(line)
    if (heading) {
      flushList()
      const level = heading[1].length
      html.push(`<h${level}>${renderInline(heading[2])}</h${level}>`)
      continue
    }
    if (unordered || ordered) {
      const nextTag = ordered ? 'ol' : 'ul'
      if (list.length > 0 && listTag !== nextTag) flushList()
      listTag = nextTag
      list.push((ordered ?? unordered)![1])
      continue
    }
    flushList()
    if (line.trim() === '') continue
    if (rule) {
      html.push('<hr />')
      continue
    }
    if (quote) {
      html.push(`<blockquote>${renderInline(quote[1])}</blockquote>`)
      continue
    }
    if (/^%%CODE\d+%%$/.test(line.trim())) {
      html.push(line.trim())
      continue
    }
    html.push(`<p>${renderInline(line)}</p>`)
  }
  flushList()

  return html.join('').replace(/%%CODE(\d+)%%/g, (_match, index: string) => blocks[Number(index)] ?? '')
}
