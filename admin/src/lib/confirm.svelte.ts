type ConfirmRequest = {
  title: string
  message: string
  confirmLabel: string
  danger: boolean
  resolve: (value: boolean) => void
}

export const confirmState = $state({ request: null as ConfirmRequest | null })

export function confirmAction(
  message: string,
  options: { title?: string; confirmLabel?: string; danger?: boolean } = {},
): Promise<boolean> {
  confirmState.request?.resolve(false)
  return new Promise((resolve) => {
    confirmState.request = {
      title: options.title ?? 'Please confirm',
      message,
      confirmLabel: options.confirmLabel ?? 'Confirm',
      danger: options.danger ?? true,
      resolve,
    }
  })
}

export function settleConfirm(value: boolean): void {
  const request = confirmState.request
  confirmState.request = null
  request?.resolve(value)
}
