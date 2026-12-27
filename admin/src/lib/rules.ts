import type { AccessRule, EntityRules, EntityType } from './types'

export type RuleName = keyof EntityRules

export function ruleNamesFor(type: EntityType): RuleName[] {
  return type === 'view' ? ['list', 'get'] : ['list', 'get', 'add', 'update', 'delete']
}

export function ruleDraft(rule?: AccessRule | null): Required<AccessRule> {
  return { mode: rule?.mode ?? '', expr: rule?.expr ?? '', entity: rule?.entity ?? '' }
}

export function rulePayload(rule: AccessRule): AccessRule {
  const mode = rule.mode ?? ''
  const payload: AccessRule = { mode, expr: mode === 'custom' ? (rule.expr ?? '').trim() : '' }
  const entity = (rule.entity ?? '')
    .split(',')
    .map((item) => item.trim())
    .filter(Boolean)
    .join(',')
  if (mode === 'auth' && entity) payload.entity = entity
  return payload
}

export function sameRule(left: AccessRule, right: AccessRule): boolean {
  return JSON.stringify(rulePayload(left)) === JSON.stringify(rulePayload(right))
}

export function describeRule(rule: AccessRule | undefined): string {
  const mode = rule?.mode ?? ''
  if (mode === 'public') return 'public'
  if (mode === 'auth') return rule?.entity ? `auth (${rule.entity})` : 'any signed-in user'
  if (mode === 'custom') return rule?.expr || 'custom (empty)'
  return 'admin only'
}
