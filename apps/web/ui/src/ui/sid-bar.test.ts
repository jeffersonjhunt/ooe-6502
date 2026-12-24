// @vitest-environment happy-dom
import { describe, expect, test } from "vitest";
import { FakePort } from "../port/fake-port";
import { until } from "../test-until";
import { sidBar } from "./sid-bar";

const $ = (el: HTMLElement, id: string) => el.querySelector<HTMLElement>(`[data-testid="${id}"]`)!;
/** The now-playing pill's parts, while it shows. */
const visible = (pill: HTMLElement) => (pill.hidden ? [] : ["sid-title", "sid-prev", "sid-song", "sid-next", "sid-stop"].filter((id) => !$(pill, id).hidden));

/** A .sid file picked: the caller waits for what the bar does with it. */
function pick(bar: HTMLElement, name: string, bytes = new Uint8Array([1, 2, 3, 4])) {
  const input = $(bar, "sid-file") as HTMLInputElement;
  Object.defineProperty(input, "files", { configurable: true, value: [new File([bytes], name)] });
  input.dispatchEvent(new Event("change"));
}

function make(caps = { sid: true }) {
  const port = new FakePort(caps);
  const sound = { on: false, ons: 0 };
  const bar = sidBar(port, {
    soundOn: () => !sound.on && ((sound.on = true), ++sound.ons, true),
    soundOff: () => void (sound.on = false),
  });
  port.onFrame(bar.update);
  return { port, bar, el: bar.element, pill: bar.pill, sound, playing: () => sound.ons };
}

describe("the tune", () => {
  test("hidden where the port can't play one", () => {
    expect(make({ sid: false }).el.hidden).toBe(true);
    expect(make().el.hidden).toBe(false);
  });

  test("a file chosen: Sound on, onto the card, its name, author and song; ◀ ▶ step the songs", async () => {
    const { port, el, pill, playing } = make();
    expect(visible(pill)).toEqual([]);
    pick(el, "tone.sid", new Uint8Array(10));
    await until(() => expect($(pill, "sid-song").textContent).toBe("1/3"), "the tune playing");
    expect(playing()).toBe(1);
    expect(port.callsTo("playSid")).toEqual([[10, 0]]);
    expect($(pill, "sid-title").textContent).toBe("Fake Tune — Nobody (2026)");
    expect($(pill, "sid-song").textContent).toBe("1/3");
    expect(visible(pill)).toEqual(["sid-title", "sid-prev", "sid-song", "sid-next", "sid-stop"]);
    expect(($(pill, "sid-prev") as HTMLButtonElement).disabled).toBe(true);
    $(pill, "sid-next").click();
    await until(() => expect($(pill, "sid-song").textContent).toBe("2/3"), "song 2");
    $(pill, "sid-next").click();
    await until(() => expect($(pill, "sid-song").textContent).toBe("3/3"), "song 3");
    expect(port.callsTo("playSong")).toEqual([[2], [3]]);
    expect(($(pill, "sid-next") as HTMLButtonElement).disabled).toBe(true);
    $(pill, "sid-next").click(); // past the last: nothing (a song asked for is asked at once, before any await)
    expect(port.callsTo("playSong").length).toBe(2);
    $(pill, "sid-prev").click();
    await until(() => expect($(pill, "sid-song").textContent).toBe("2/3"), "song 2 again");
    expect(port.callsTo("playSong").at(-1)).toEqual([2]);
  });

  test("Stop stops it; a card that stopped by itself (START, power) forgets it too", async () => {
    const { port, el, pill } = make();
    pick(el, "a.sid");
    await until(() => expect(visible(pill).length).toBe(5), "the tune playing");
    port.emit({ soundRunning: true });
    expect(visible(pill).length).toBe(5);
    $(pill, "sid-stop").click();
    expect(port.callsTo("stopSid").length).toBe(1);
    expect(visible(pill)).toEqual([]);
    pick(el, "b.sid");
    await until(() => expect(visible(pill).length).toBe(5), "the tune playing");
    port.emit({ soundRunning: false }); // START's /RESET
    expect(port.callsTo("stopSid").length).toBe(2);
    expect(visible(pill)).toEqual([]);
    expect($(el, "sid-note").textContent).toBe("The machine stopped the card: the tune stopped");
  });

  test("what the card can't give it, and a refusal, in the note", async () => {
    const { port, el, pill, playing } = make();
    port.tune = { ...(port.tune as object), rsid: true, warnings: ["it needs a third SID, at $D440"] } as typeof port.tune;
    pick(el, "big.sid");
    await until(() => expect($(el, "sid-note").textContent).toBe("The card can't play all of it: it needs a third SID, at $D440; it may stay silent"), "the note");
    port.tune = "not a .sid file (no PSID or RSID header)";
    pick(el, "x.txt");
    await until(() => expect($(el, "sid-note").textContent).toBe("x.txt: not a .sid file (no PSID or RSID header)"), "the note");
    expect(playing()).toBe(1); // Sound on for the tune that played, not for the refusal
    expect(visible(pill).length).toBe(5); // the tune before plays on
  });

  test("a file given without the click turns Sound on in the change, before any await, and off again if refused", async () => {
    const { port, el, sound } = make();
    port.tune = "not a .sid file (no PSID or RSID header)";
    const input = $(el, "sid-file") as HTMLInputElement;
    Object.defineProperty(input, "files", { configurable: true, value: [new File([new Uint8Array(4)], "x.txt")] });
    input.dispatchEvent(new Event("change"));
    expect(sound.on).toBe(true); // before any await
    await until(() => expect($(el, "sid-note").textContent).toBe("x.txt: not a .sid file (no PSID or RSID header)"), "the refusal");
    expect(sound.on).toBe(false); // refused: not left on
    sound.on = true; // on already, by the user: a refusal leaves it on
    pick(el, "y.txt");
    await until(() => expect($(el, "sid-note").textContent).toBe("y.txt: not a .sid file (no PSID or RSID header)"), "the refusal");
    expect(sound.on).toBe(true);
  });

  test("Play .sid… turns Sound on in its click, before the picker; a cancel turns it off again if it was off", async () => {
    const { el, pill, sound, playing } = make();
    const input = $(el, "sid-file") as HTMLInputElement;
    let onAtPick = false;
    input.click = () => void (onAtPick = sound.on);
    $(el, "sid-play").click();
    expect(onAtPick).toBe(true); // the AudioContext starts inside the click, not after the file's await
    input.dispatchEvent(new Event("cancel"));
    expect(sound.on).toBe(false);
    $(el, "sid-play").click();
    pick(el, "a.sid");
    await until(() => expect(visible(pill).length).toBe(5), "the tune playing");
    expect(sound.on).toBe(true);
    expect(playing()).toBe(2); // the pick did not turn it on a second time
    $(el, "sid-play").click(); // on already, by the tune: a cancel leaves it on
    input.dispatchEvent(new Event("cancel"));
    expect(sound.on).toBe(true);
  });
});
