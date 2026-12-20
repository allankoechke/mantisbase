export const schemaState = $state({
  revision: 0,
})

export function bumpSchemas(): void {
  schemaState.revision += 1
}
