/**
 * The UI tests' wait: on the state a test asserts, not on a guessed number of event-loop turns.
 *
 * `check` is tried at once, then after each turn of the event loop (a zero-delay timer, so a file read, a fetch or a
 * port call the page started gets its turn too), until it holds: it holds when it returns (or, async, resolves to)
 * anything but `false` without throwing, so an `expect(...)` can be the check. If it still fails after `turns` turns
 * the wait fails, with `what` and the check's last error: never a silent pass. The limit is a count of turns, never
 * time on a clock.
 */
export async function until(check: () => unknown | Promise<unknown>, what = "the state the test waits for", turns = 1000): Promise<void> {
  let last: unknown = null;
  for (let i = 0; ; ++i) {
    try {
      if ((await check()) !== false) return;
      last = null;
    } catch (err) {
      last = err;
    }
    if (i >= turns) break;
    await new Promise((r) => setTimeout(r, 0));
  }
  const why = last instanceof Error ? `: ${last.message}` : "";
  throw new Error(`until: ${what}, not reached in ${turns} turns${why}`);
}
