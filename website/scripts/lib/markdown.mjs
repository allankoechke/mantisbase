import GithubSlugger from 'github-slugger';
import YAML from 'yaml';

/**
 * Walk the lines of a Markdown document and report whether each line is
 * inside a fenced code block. Fence lines themselves count as code.
 */
export function* scanLines(text) {
  let fence = null;
  const lines = text.split('\n');
  for (let i = 0; i < lines.length; i++) {
    const line = lines[i];
    const m = /^(\s*(?:>\s*)*)(`{3,}|~{3,})(.*)$/.exec(line);
    if (fence) {
      if (m && m[2][0] === fence[0] && m[2].length >= fence.length && !m[3].trim()) {
        fence = null;
        yield { line, i, code: true, close: true };
      } else {
        yield { line, i, code: true };
      }
      continue;
    }
    if (m && !(m[2][0] === '`' && m[3].includes('`'))) {
      fence = m[2];
      yield { line, i, code: true, open: true, info: m[3].trim() };
      continue;
    }
    yield { line, i, code: false };
  }
}

/** Apply `fn` to every line outside fenced code. */
export function mapProse(text, fn) {
  const out = [];
  for (const { line, i, code } of scanLines(text)) out.push(code ? line : fn(line, i));
  return out.join('\n');
}

/** Apply `fn` to the parts of a line outside inline code spans. */
export function mapOutsideInlineCode(line, fn) {
  const re = /(`+)(?!`)([\s\S]*?[^`])\1(?!`)/g;
  let out = '';
  let last = 0;
  for (const m of line.matchAll(re)) {
    out += fn(line.slice(last, m.index)) + m[0];
    last = m.index + m[0].length;
  }
  return out + fn(line.slice(last));
}

export function parseFrontmatter(text) {
  const clean = text.replace(/^\uFEFF/, '').replace(/\r\n/g, '\n');
  const m = /^---\n([\s\S]*?)\n---\n?/.exec(clean);
  if (!m) return { data: {}, body: clean, hasFrontmatter: false };
  return { data: YAML.parse(m[1]) ?? {}, body: clean.slice(m[0].length), hasFrontmatter: true };
}

export function stringifyFrontmatter(data, body) {
  return `---\n${YAML.stringify(data, { lineWidth: 0 }).trimEnd()}\n---\n\n${body.replace(/^\n+/, '')}`;
}

export function headingText(raw) {
  return raw
    .replace(/!?\[([^\]]*)\]\([^)]*\)/g, '$1')
    .replace(/`([^`]*)`/g, (_, c) => c.replace(/[<>]/g, ''))
    .replace(/<[^>]+>/g, '')
    .replace(/(\*\*|__)(.+?)\1/g, '$2')
    .replace(/(^|\W)[*_](.+?)[*_](?=\W|$)/g, '$1$2')
    .replace(/\\([\\`*_{}[\]()#+\-.!<>|])/g, '$1')
    .trim();
}

/** List ATX headings with the anchors the site will give them. */
export function headings(text) {
  const slugger = new GithubSlugger();
  const result = [];
  for (const { line, i, code } of scanLines(text)) {
    if (code) continue;
    const m = /^ {0,3}(#{1,6})\s+(.*?)\s*#*\s*$/.exec(line);
    if (!m) continue;
    const title = m[2];
    result.push({ level: m[1].length, title, anchor: slugger.slug(headingText(title)), line: i });
  }
  return result;
}

const LINK_RE = /(!?)\[((?:[^\[\]`]|`[^`]*`|\[[^\]]*\])*)\]\(((?:[^()\s]|\([^()]*\)|@ref [^()\s][^)]*)+)(\s+"[^"]*")?\)/g;

/** Rewrite inline Markdown links and images outside code. */
export function mapLinks(text, fn) {
  return mapProse(text, (line) => {
    if (!line.includes('](')) return line;
    // Hide inline code that is not part of a link label.
    const spans = [];
    const masked = line.replace(/(`+)(?!`)([\s\S]*?[^`])\1(?!`)/g, (s) => {
      spans.push(s);
      return `\u0000${spans.length - 1}\u0000`;
    });
    const unmask = (s) => s.replace(/\u0000(\d+)\u0000/g, (_, n) => spans[n]);
    const replaced = masked.replace(LINK_RE, (whole, bang, label, href, title) => {
      const res = fn({ href: unmask(href), label: unmask(label), image: bang === '!' });
      if (res === undefined || res === null) return whole;
      if (typeof res === 'object') return res.raw;
      return `${bang}[${label}](${res}${title ?? ''})`;
    });
    return unmask(replaced);
  });
}

export function escapeHtml(s) {
  return String(s).replace(/&/g, '&amp;').replace(/</g, '&lt;').replace(/>/g, '&gt;').replace(/"/g, '&quot;');
}

/** First paragraph of a page as plain text, for descriptions. */
export function summarize(body, max = 180) {
  const para = [];
  for (const { line, code } of scanLines(body)) {
    const t = line.trim();
    if (code || !t || /^(#|\||<|>|[-*+] |\d+\. |:::|---)/.test(t)) {
      if (para.length) break;
      continue;
    }
    para.push(t);
  }
  const text = headingText(para.join(' ')).replace(/\s+/g, ' ');
  if (text.length <= max) return text;
  return text.slice(0, text.lastIndexOf(' ', max - 1)).replace(/[,;:.\s]+$/, '') + '…';
}
