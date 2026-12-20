// @vitest-environment happy-dom
import { describe, expect, test } from "vitest";
import { h } from "./dom";
import { PROFILES } from "../machine";
import { STATEMENT, credits, settingsPanel } from "./settings";

function make() {
  const joysticks = h("div", { class: "row-wrap" }, "the sticks");
  const s = settingsPanel({ roms: [], drives: [], sd: h("div", {}), sound: h("div", {}), joysticks, controllers: h("div", { class: "row-wrap" }), phosphor: h("div", {}) });
  document.body.replaceChildren(s.element);
  const section = s.element.querySelector<HTMLElement>('[data-testid="settings-joysticks"]')!;
  return { s, section };
}

describe("the Settings drawer", () => {
  test("Joysticks, heading and all, is hidden until the machine says it has the ports", () => {
    const { s, section } = make();
    expect(section.hidden).toBe(true);
    expect(s.at("joysticks").closest("[hidden]")).toBe(section); // the heading with it
    s.show("joysticks", true);
    expect(section.hidden).toBe(false);
    expect(s.at("joysticks").closest("[hidden]")).toBe(null);
    s.show("joysticks", false); // a machine without them
    expect(section.hidden).toBe(true);
  });

  test("the other sections are not hidden by it", () => {
    const { s } = make();
    for (const id of ["roms", "disk", "sd", "sound", "display", "about"] as const) expect(s.at(id).closest("[hidden]")).toBe(null);
  });
});

describe("About", () => {
  test("on both machines, it carries the products' statement: the licences and the trademarks", () => {
    for (const m of [PROFILES.oo1, PROFILES.oo2]) expect(credits(m).querySelector('[data-testid="credits-statement"]')?.textContent).toBe(STATEMENT);
    expect(STATEMENT).toContain("Released under the MIT License.");
    expect(STATEMENT).toContain("are trademarks of One Off Endeavors, LLC, used only with its written permission.");
  });

  // The OO-2's page fetches its card from the site (W5): About says from where, and that it is checked; the OO-1's
  // About, whose card is the core's own, is as it was.
  test("on the OO-2, it says where OODOS's card comes from and that its sha256 is checked; the OO-1's says nothing of it", () => {
    expect(credits(PROFILES.oo2).querySelector('[data-testid="credits-card"]')?.textContent).toBe(
      "OODOS's card is fetched from assets.oneoffendeavors.com, and its sha256 is checked before it goes in the slot.",
    );
    expect(credits(PROFILES.oo1).querySelector('[data-testid="credits-card"]')).toBe(null);
    expect(credits(PROFILES.oo1).textContent).not.toContain("assets.oneoffendeavors.com");
  });
});
