# Adversarial review: divergence pairs (all fixed in the spine)

1. Poller ↔ browser: `age_ms` semantics and the progress formula. Fixed in AD-5.
2. Command queue ↔ spotify adapter: device binding at acceptance vs at dispatch. Fixed in AD-4 (dispatch-time revalidation).
3. Token manager ↔ scheduler: refresh deadlock after a 401. Fixed in AD-4 (refresh runs first; the command gives up its slot and retries once).
4. Queue ↔ browser: command correlation and the `superseded` outcome. Fixed in AD-4 (per-class `commands`).
5. API ↔ browser: nested error schema and `/api/sync` payload. Fixed in AD-5.
