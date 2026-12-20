export const authState = $state({
  ready: true,
  authenticated: false,
})

export function setAuthenticated(value: boolean): void {
  authState.authenticated = value
}
