const PREFIX = 'mb-avatar:'

type Design = { name: string; bg: string; art: string }

const DESIGNS: Design[] = [
  {
    name: 'Sunrise',
    bg: '#f2c14e',
    art: '<circle cx="32" cy="38" r="16" fill="#e4572e"/><path d="M0 42h64v22H0z" fill="#29335c"/><path d="M14 50h36M22 56h20" stroke="#f2c14e" stroke-width="3" stroke-linecap="round"/>',
  },
  {
    name: 'Tide',
    bg: '#1b4965',
    art: '<path d="M0 28c11-10 21 10 32 0s21 10 32 0v36H0z" fill="#5fa8d3"/><path d="M0 42c11-10 21 10 32 0s21 10 32 0v22H0z" fill="#cae9ff"/>',
  },
  {
    name: 'Orbit',
    bg: '#2d1e4a',
    art: '<ellipse cx="32" cy="32" rx="24" ry="10" fill="none" stroke="#c3a6ff" stroke-width="3" transform="rotate(-30 32 32)"/><circle cx="32" cy="32" r="10" fill="#ff8fab"/><circle cx="50" cy="20" r="4" fill="#fff"/>',
  },
  {
    name: 'Peaks',
    bg: '#a7e8bd',
    art: '<path d="M-4 64 22 18l26 46z" fill="#2a9d8f"/><path d="M22 64l22-34 24 34z" fill="#1d5c63"/><circle cx="46" cy="16" r="6" fill="#fff6d6"/>',
  },
  {
    name: 'Mosaic',
    bg: '#f4efe3',
    art: '<path d="M0 0h32v32H0z" fill="#e76f51"/><path d="M32 32h32v32H32z" fill="#264653"/><circle cx="48" cy="16" r="10" fill="#e9c46a"/><path d="M0 64V40a24 24 0 0 1 24 24z" fill="#2a9d8f"/>',
  },
  {
    name: 'Bloom',
    bg: '#ffd6e0',
    art: '<g fill="#c9184a"><circle cx="32" cy="18" r="11"/><circle cx="46" cy="32" r="11"/><circle cx="32" cy="46" r="11"/><circle cx="18" cy="32" r="11"/></g><circle cx="32" cy="32" r="8" fill="#ffb703"/>',
  },
  {
    name: 'Prism',
    bg: '#14213d',
    art: '<path d="M32 10 54 50H10z" fill="#4cc9f0"/><path d="M32 10 54 50H32z" fill="#4361ee"/><path d="M32 30 43 50H21z" fill="#f72585"/>',
  },
  {
    name: 'Dunes',
    bg: '#f6bd60',
    art: '<path d="M0 30c16-12 30 8 64-6v40H0z" fill="#f28482"/><path d="M0 46c20 8 34-14 64-4v22H0z" fill="#9c4f3d"/><circle cx="18" cy="14" r="5" fill="#fff8e7"/>',
  },
  {
    name: 'Rings',
    bg: '#0f766e',
    art: '<g fill="none" stroke="#99f6e4" stroke-width="4"><circle cx="20" cy="44" r="10"/><circle cx="20" cy="44" r="22"/><circle cx="20" cy="44" r="34"/></g><circle cx="20" cy="44" r="4" fill="#fde68a"/>',
  },
  {
    name: 'Confetti',
    bg: '#3d5a80',
    art: '<circle cx="18" cy="20" r="8" fill="#ee6c4d"/><rect x="36" y="12" width="14" height="14" rx="3" fill="#98c1d9" transform="rotate(20 43 19)"/><path d="M14 50l10-16 10 16z" fill="#e0fbfc"/><circle cx="46" cy="44" r="9" fill="#ffd166"/>',
  },
]

export type Avatar = { id: string; name: string; src: string }

export const AVATARS: Avatar[] = DESIGNS.map(({ name, bg, art }) => ({
  id: `${PREFIX}${name.toLowerCase()}`,
  name,
  src: `data:image/svg+xml,${encodeURIComponent(
    `<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 64 64"><rect width="64" height="64" fill="${bg}"/>${art}</svg>`,
  )}`,
}))

/** Resolve a stored avatar value to an image source. */
export function avatarSrc(value: string | null | undefined): string {
  if (!value) return ''
  if (value.startsWith(PREFIX)) return AVATARS.find((avatar) => avatar.id === value)?.src ?? ''
  return /^https?:\/\//i.test(value) ? value : ''
}
