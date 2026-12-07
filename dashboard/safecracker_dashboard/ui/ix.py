"""Siemens iX web components in NiceGUI.

The components come from dashboard/vendor/ (vendor.py). iX fires its own
events in camelCase (`valueChange`); Vue listens for kebab-case names, so a
small script fires each again as `value-change` on the same element.
"""
from __future__ import annotations

import asyncio
import inspect
import json
import re
from collections.abc import Callable
from pathlib import Path

from nicegui import ui

from .. import vendor

THEMES = json.loads((Path(__file__).parent / "ix_echarts_themes.json").read_text())

HEAD = """
<link rel="preconnect" href="https://fonts.googleapis.com">
<link rel="stylesheet" href="https://fonts.googleapis.com/css2?family=IBM+Plex+Sans:wght@400;500;600;700&family=IBM+Plex+Mono&display=swap">
<link rel="stylesheet" href="/ix/siemens-ix.css">
<meta name="ix-icons:path" content="/ixicons/svg">
<script>
document.documentElement.dataset.ixTheme = 'classic';
document.documentElement.dataset.ixColorSchema = 'system';
for (const n of ['valueChange', 'checkedChange', 'selectionChange'])
  document.addEventListener(n, e => e.target.dispatchEvent(
    new CustomEvent(n.replace(/[A-Z]/g, c => '-' + c.toLowerCase()), {detail: e.detail})));
</script>
<script type="module" src="/ixicons/ix-icons.esm.js"></script>
<script type="module" src="/ix/siemens-ix.esm.js"></script>
<style>
html[data-ix-theme][data-ix-color-schema] {
  --theme-font-sans: 'IBM Plex Sans', system-ui, sans-serif;
  --theme-font-family: 'IBM Plex Sans', system-ui, sans-serif;
}
body, .nicegui-content { background: var(--theme-color-1); color: var(--theme-color-std-text);
  font-family: var(--theme-font-sans); margin: 0; padding: 0 !important; }
.q-page, .q-layout, .nicegui-layout { background: transparent; }
.nicegui-content { align-items: stretch !important; gap: 0 !important; }
.sc-head, .sc-nav, .sc-body, .sc-banner { width: 100%; box-sizing: border-box; }
.sc-banner { padding: 12px 16px 0; display: grid; gap: 8px; }
.sc-banner:empty { display: none; }
.sc-head { position: sticky; top: 0; z-index: 20; display: flex; flex-wrap: wrap; align-items: center; gap: 12px 20px;
  padding: 10px 16px; background: var(--theme-color-2); border-bottom: 1px solid var(--theme-color-soft-bdr); }
.sc-brand { font: 600 16px/20px var(--theme-font-sans); }
.sc-state { display: flex; flex-direction: column; min-width: 150px; }
.sc-state-name { font: 600 20px/24px var(--theme-font-sans); }
.sc-sub { font: 400 13px/18px var(--theme-font-sans); color: var(--theme-color-soft-text); }
.sc-grow { flex: 1 1 auto; }
.sc-btns { display: flex; flex-wrap: wrap; gap: 8px; align-items: center; }
.sc-nav { display: flex; gap: 4px; padding: 8px 16px 0; border-bottom: 1px solid var(--theme-color-soft-bdr);
  background: var(--theme-color-2); overflow-x: auto; }
.sc-tab { padding: 8px 14px; cursor: pointer; border-bottom: 2px solid transparent; white-space: nowrap;
  font: 500 14px/20px var(--theme-font-sans); color: var(--theme-color-soft-text); }
.sc-tab.on { color: var(--theme-color-std-text); border-bottom-color: var(--theme-color-primary); }
.sc-body { padding: 16px; display: grid; gap: 16px; }
.sc-grid2 { display: grid; gap: 16px; grid-template-columns: minmax(300px, 1fr) minmax(0, 2fr); align-items: start; }
@media (max-width: 1000px) { .sc-grid2 { grid-template-columns: 1fr; } }
.sc-panel { background: var(--theme-color-2); border: 1px solid var(--theme-color-soft-bdr); border-radius: 4px;
  padding: 16px; min-width: 0; display: flex; flex-direction: column; gap: 10px; }
.sc-panel h2 { margin: 0; font: 600 15px/20px var(--theme-font-sans); }
.sc-row { display: flex; flex-wrap: wrap; gap: 8px; align-items: end; }
.sc-readout { font: 600 40px/1.1 var(--theme-font-sans); font-variant-numeric: tabular-nums; }
.sc-kv { display: grid; grid-template-columns: max-content 1fr; gap: 4px 16px; font-size: 14px; }
.sc-kv > :nth-child(odd) { color: var(--theme-color-soft-text); }
.sc-kv > * { min-width: 0; overflow-wrap: anywhere; }  /* a long run folder path wraps inside the panel */
.sc-num { font-variant-numeric: tabular-nums; }
.sc-table { width: 100%; border-collapse: collapse; font-size: 13px; }
.sc-table th { text-align: left; font-weight: 600; color: var(--theme-color-soft-text); padding: 6px 8px;
  border-bottom: 1px solid var(--theme-color-soft-bdr); position: sticky; top: 0; background: var(--theme-color-2); }
.sc-table td { padding: 5px 8px; border-bottom: 1px solid var(--theme-color-soft-bdr); font-variant-numeric: tabular-nums; }
.sc-rows { max-height: 420px; overflow: auto; }
.sc-pick { cursor: pointer; }
.sc-pick:hover td { background: var(--theme-color-ghost--hover); }
.sc-pick.on td { background: var(--theme-color-ghost--selected); }
.sc-mono { font-family: 'IBM Plex Mono', ui-monospace, monospace; font-size: 12.5px; white-space: pre-wrap; word-break: break-all; }
.sc-log { height: 460px; overflow: auto; background: var(--theme-color-1); border: 1px solid var(--theme-color-soft-bdr);
  padding: 8px; }
.sc-hidden { display: none !important; }
.sc-err { margin: 0; color: var(--theme-color-alarm-text, var(--theme-color-alarm)); }
.sc-warn { color: var(--theme-color-warning-text, var(--theme-color-warning)); font-weight: 600; }
.sc-alarm { color: var(--theme-color-alarm-text, var(--theme-color-alarm)); font-weight: 600; }
.sc-center { display: flex; flex-direction: column; align-items: center; gap: 12px; padding: 16px 0; text-align: center; }
.sc-tag { display: inline-block; padding: 1px 8px; border-radius: 10px; font-size: 12px;
  border: 1px solid var(--theme-color-soft-bdr); color: var(--theme-color-soft-text); }
ix-input, ix-number-input, ix-select { min-width: 110px; }
</style>
"""


def register_static(app) -> None:
    if not vendor.ready():
        vendor.fetch()
    app.add_static_files("/ix", vendor.VENDOR / "ix")
    app.add_static_files("/ixicons", vendor.VENDOR / "ix-icons")


def slug(text: str) -> str:
    """A class name from a label, for tests and styles: "New value" -> f-new-value."""
    return "f-" + re.sub(r"[^a-z0-9]+", "-", text.lower()).strip("-")


class Button:
    """ix-button with text that can change."""

    def __init__(self, text: str, on_click: Callable | None = None, variant: str = "secondary",
                 icon: str | None = None):
        self.el = ui.element("ix-button").props(f"variant={variant}" + (f" icon={icon}" if icon else ""))
        with self.el:
            self._label = ui.label(text).style("display:inline")
        self._text, self._enabled = text, True
        if on_click:
            self.el.on("click", lambda: self._enabled and on_click())

    def text(self, t: str) -> None:
        if t != self._text:
            self._text = t
            self._label.set_text(t)

    def enable(self, on: bool) -> None:
        if on != self._enabled:
            self._enabled = on
            if on:
                self.el.props(remove="disabled")
            else:
                self.el.props("disabled")

    def variant(self, v: str) -> None:
        self.el.props(f"variant={v}")


class Field:
    """ix-input; `value` follows what is typed."""

    def __init__(self, label: str, value="", width: str = "140px", on_enter: Callable | None = None,
                 placeholder: str = "", password: bool = False, helper: str = "", max_length: int | None = None,
                 on_change: Callable[[str], None] | None = None):
        self.value = "" if value is None else str(value)
        self.el = ui.element("ix-input").classes(slug(label)).style(f"width:{width}")
        self.el.props["label"] = label
        self.el.props["value"] = self.value
        if placeholder:
            self.el.props["placeholder"] = placeholder
        if password:  # masked, with iX's show/hide button
            self.el.props["type"] = "password"
        if helper:
            self.el.props["helper-text"] = helper
        if max_length:
            self.el.props["max-length"] = max_length
        self._on_change = on_change
        self.el.on("value-change", self._changed, ["detail"])
        if on_enter:
            self.el.on("keydown.enter", lambda: on_enter())

    def _changed(self, e) -> None:
        self.value = "" if e.args.get("detail") is None else str(e.args["detail"])
        # Kept in the element too, without sending it: a redraw of the
        # element puts back the value it holds, not the one it was made with.
        # Not a password, which stays in this object alone (improv.py).
        if self.el.props.get("type") != "password":
            self.el.props["value"] = self.value
        if self._on_change:
            self._on_change(self.value)

    def set(self, value) -> None:
        self.value = "" if value is None else str(value)
        self.el.props["value"] = self.value
        self.el.update()

    def number(self) -> float | None:
        try:
            return float(self.value)
        except ValueError:
            return None


class Select:
    def __init__(self, label: str, options: dict[str, str], value: str, on_change: Callable | None = None,
                 width: str = "180px"):
        self.value = value
        self.el = ui.element("ix-select").classes(slug(label)).style(f"width:{width}")
        self.el.props["label"] = label
        self.el.props["value"] = value
        self.el.props("hide-list-header")
        with self.el:
            for v, text in options.items():
                item = ui.element("ix-select-item")
                item.props["value"] = v
                item.props["label"] = text
        self._cb = on_change
        self.el.on("value-change", self._changed, ["detail"])

    def _changed(self, e) -> None:
        v = e.args.get("detail")
        self.value = v[0] if isinstance(v, list) and v else v
        if self._cb:
            result = self._cb(self.value)
            if inspect.isawaitable(result):
                asyncio.get_running_loop().create_task(result)

    def enable(self, on: bool) -> None:
        if on:
            self.el.props(remove="disabled")
        else:
            self.el.props("disabled")

    def set(self, value: str) -> None:
        if value != self.value or self.el.props.get("value") != value:
            self.value = value
            self.el.props["value"] = value
            self.el.update()


def message_bar(kind: str = "warning"):
    """ix-message-bar; `kind` is info, warning, danger or success."""
    return ui.element("ix-message-bar").props(f"type={kind} persistent")
