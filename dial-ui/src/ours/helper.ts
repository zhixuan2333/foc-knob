// foc-knob: the small server on this Mac (server.py) that the browser needs for the volume, scrolling and so on.
export async function ask<T>(path: string, body: unknown = null): Promise<T> {
	const r = await fetch(`/api/${path}`, {method: 'POST', headers: {'X-Knob': '1'}, body: JSON.stringify(body)})
	if (!r.ok) throw new Error(r.status === 404 || r.status === 501 ? 'start.command から開き直して' : `サーバーのエラー (${r.status})`)
	return r.json()
}

export function load<T>(key: string, otherwise: T): T {
	try {
		return JSON.parse(localStorage.getItem(`foc-knob.${key}`) ?? 'null') ?? otherwise
	} catch {
		return otherwise
	}
}
export const save = (key: string, value: unknown) => localStorage.setItem(`foc-knob.${key}`, JSON.stringify(value))
export const clock = (s: number) => `${Math.floor(s / 60)}:${String(Math.floor(s % 60)).padStart(2, '0')}`
