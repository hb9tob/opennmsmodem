"""Widget layer shared by the GUI.

When CustomTkinter is installed, the GUI draws with CustomTkinter widgets; otherwise it uses plain tkinter
widgets with the same palette and font. Set OPENNMSMODEM_GUI_NO_CTK=1 to force the plain tkinter path.
Every widget here is light-themed and takes the Orbitron family set by set_family().
"""

import os
import tkinter as tk

from i18n import t

if os.environ.get("OPENNMSMODEM_GUI_NO_CTK") == "1":
    ctk = None
else:
    try:
        import customtkinter as ctk
    except Exception:
        ctk = None

USE_CTK = ctk is not None

P = {
    "bg": "#EDF1F6",
    "panel": "#FFFFFF",
    "border": "#C6D0DC",
    "text": "#1B2430",
    "muted": "#5C6878",
    "accent": "#1F5FAD",
    "accent_hover": "#184C8A",
    "danger": "#B83227",
    "danger_hover": "#952820",
    "secondary_hover": "#E6EDF6",
    "ok": "#23854A",
    "warn": "#C97A00",
    "led_off": "#D3DAE3",
    "log_bg": "#FBFCFE",
    "select": "#DCE8F7",
}

FAMILY = "TkDefaultFont"
MONO = "Courier"
SCALE = 1.0          # UI scale factor (1.0 = 96 dpi, 100 %)


def S(n):
    """Pixels at the current UI scale (for padding, canvas sizes and similar)."""
    return max(1, round(n * SCALE))


def tfont(size, bold=False):
    """Font for plain tkinter widgets: points are scaled with the UI scale."""
    size = max(1, round(size * SCALE))
    return (FAMILY, size, "bold") if bold else (FAMILY, size)


def tmono(size, bold=False):
    size = max(1, round(size * SCALE))
    return (MONO, size, "bold") if bold else (MONO, size)


def apply_scale(root, scale):
    """Sets the UI scale. Tk points are fixed to 96 dpi so that SCALE alone decides the size."""
    global SCALE
    SCALE = scale
    root.tk.call("tk", "scaling", 96 / 72)
    if USE_CTK:
        ctk.set_widget_scaling(scale)
        ctk.set_window_scaling(scale)


def detect_scale(root):
    """Scale from the screen's dots per inch: 96 dpi -> 1.0, 192 dpi -> 2.0."""
    try:
        dpi = float(root.winfo_fpixels("1i"))
    except tk.TclError:
        dpi = 96.0
    return round(dpi / 96.0, 2)


def window_size(root, w, h):
    """Geometry string for a window designed at 100 %, fitted to the screen."""
    sw, sh = root.winfo_screenwidth(), root.winfo_screenheight()
    w, h = min(int(w * SCALE), int(sw * 0.95)), min(int(h * SCALE), int(sh * 0.92))
    if USE_CTK:
        w, h = round(w / SCALE), round(h / SCALE)   # CustomTkinter applies the scale itself
    return f"{w}x{h}"


def work_area(root):
    """(width, height) of the usable desktop: the screen minus taskbars where the OS reports them."""
    sw, sh = root.winfo_screenwidth(), root.winfo_screenheight()
    if os.name == "nt":
        try:
            import ctypes
            from ctypes import wintypes
            rect = wintypes.RECT()
            spi_getworkarea = 0x0030
            if ctypes.windll.user32.SystemParametersInfoW(spi_getworkarea, 0, ctypes.byref(rect), 0):
                return rect.right - rect.left, rect.bottom - rect.top
        except (OSError, AttributeError):
            pass
    return sw, sh


def min_size(root, w, h):
    """Minimum window size at 100 %, limited to the screen."""
    sw, sh = root.winfo_screenwidth(), root.winfo_screenheight()
    w, h = min(int(w * SCALE), int(sw * 0.9)), min(int(h * SCALE), int(sh * 0.9))
    if USE_CTK:
        return round(w / SCALE), round(h / SCALE)
    return w, h


def set_family(name):
    global FAMILY
    FAMILY = name


def set_mono(name):
    global MONO
    MONO = name


def font(size, bold=False):
    return (FAMILY, size, "bold") if bold else (FAMILY, size)


_dialog_state = {"root": None}   # main window: default parent of the message dialogs


def make_root():
    if USE_CTK:
        # The scale is chosen by choose_scale() and applied once by apply_scale(). CustomTkinter's own per-monitor scaling would
        # multiply it again (the window grows past the screen at 125 % or more) and needs shcore.dll, which Windows 7 lacks.
        ctk.deactivate_automatic_dpi_awareness()
        ctk.set_appearance_mode("light")
        ctk.set_default_color_theme("blue")
        root = ctk.CTk()
        root.configure(fg_color=P["bg"])
    else:
        root = tk.Tk()
        root.configure(bg=P["bg"])
    _dialog_state["root"] = root
    set_window_icon(root)
    return root


def set_window_icon(root):
    """Gives the main window the application icon. Windows uses the .ico file; other systems use the PNG. A missing or
    unreadable icon file leaves the default icon."""
    folder = os.path.join(os.path.dirname(os.path.abspath(__file__)), "icons")

    def apply():
        try:
            if os.name == "nt":
                root.iconbitmap(os.path.join(folder, "opennmsmodem.ico"))
            else:
                root.iconphoto(True, tk.PhotoImage(file=os.path.join(folder, "opennmsmodem.png")))
        except (tk.TclError, OSError):
            pass

    apply()
    if USE_CTK and os.name == "nt":
        root.after(300, apply)   # CustomTkinter sets its own icon shortly after the window is created


def toplevel(parent):
    if USE_CTK:
        win = ctk.CTkToplevel(parent)
        win.configure(fg_color=P["bg"])
    else:
        win = tk.Toplevel(parent, bg=P["bg"])
    return win


def panel(parent):
    if USE_CTK:
        return ctk.CTkFrame(parent, fg_color=P["panel"], border_color=P["border"],
                            border_width=1, corner_radius=10)
    return tk.Frame(parent, bg=P["panel"], highlightbackground=P["border"], highlightthickness=1)


def label(parent, text, size=10, bold=False, muted=False, bg=None):
    if USE_CTK:
        return ctk.CTkLabel(parent, text=text, font=font(size, bold),
                            text_color=P["muted"] if muted else P["text"], fg_color="transparent")
    return tk.Label(parent, text=text, font=tfont(size, bold), bg=bg or P["panel"],
                    fg=P["muted"] if muted else P["text"])


def button(parent, text, command, style="secondary", width=130, samples=()):
    """Push button. samples: every text the button will show, so a plain tk button keeps one width for all of them (the
    CustomTkinter button has a fixed width already)."""
    if USE_CTK:
        if style == "primary":
            colors = dict(fg_color=P["accent"], hover_color=P["accent_hover"], text_color="#FFFFFF", border_width=0)
        elif style == "danger":
            colors = dict(fg_color=P["danger"], hover_color=P["danger_hover"], text_color="#FFFFFF", border_width=0)
        else:
            colors = dict(fg_color="#FFFFFF", hover_color=P["secondary_hover"], text_color=P["text"],
                          border_width=1, border_color=P["border"])
        return ctk.CTkButton(parent, text=text, command=command, width=width, height=32,
                             corner_radius=8, font=font(9, True), **colors)
    if style == "primary":
        colors = dict(bg=P["accent"], fg="#FFFFFF", activebackground=P["accent_hover"], activeforeground="#FFFFFF")
    elif style == "danger":
        colors = dict(bg=P["danger"], fg="#FFFFFF", activebackground=P["danger_hover"], activeforeground="#FFFFFF")
    else:
        colors = dict(bg="#FFFFFF", fg=P["text"], activebackground=P["secondary_hover"],
                      activeforeground=P["text"])
    chars = max(len(x) for x in (text, *samples))
    return tk.Button(parent, text=text, command=command, font=tfont(9, True), relief="flat", width=chars,
                     bd=0, padx=S(10), pady=S(5), highlightthickness=1, highlightbackground=P["border"], **colors)


def entry(parent, variable, width=170):
    if USE_CTK:
        return ctk.CTkEntry(parent, textvariable=variable, width=width, height=30, corner_radius=6,
                            fg_color="#FFFFFF", border_color=P["border"], text_color=P["text"],
                            font=font(10))
    return tk.Entry(parent, textvariable=variable, width=max(8, width // 9), font=tfont(10), bg="#FFFFFF",
                    fg=P["text"], relief="solid", bd=1, insertbackground=P["text"])


def _set_combo_state(box, state):
    # CustomTkinter versions differ in what they accept for the entry state; a refused state leaves the box as it is,
    # and the program still checks every value it reads from a combo box.
    try:
        box.configure(state=state)
    except (ValueError, TypeError, tk.TclError):
        pass


def combo(parent, variable, values, width=170, command=None, editable=False):
    """Drop-down list. Read-only unless editable is True, so a value that is not in the list cannot be typed in."""
    state = "normal" if editable else "readonly"
    if USE_CTK:
        box = ctk.CTkComboBox(parent, variable=variable, values=list(values), width=width, height=30,
                              corner_radius=6, fg_color="#FFFFFF", border_color=P["border"],
                              button_color=P["accent"], button_hover_color=P["accent_hover"],
                              dropdown_fg_color="#FFFFFF", dropdown_text_color=P["text"],
                              text_color=P["text"], font=font(10), dropdown_font=font(10),
                              command=(lambda _v: command()) if command else None)
        _set_combo_state(box, state)
        return box
    import tkinter.ttk as ttk
    box = ttk.Combobox(parent, textvariable=variable, values=list(values), width=max(8, width // 9),
                       font=tfont(10), state=state)
    if command:
        box.bind("<<ComboboxSelected>>", lambda _e: command())
    return box


def switch(parent, text, variable, command=None):
    if USE_CTK:
        return ctk.CTkSwitch(parent, text=text, variable=variable, onvalue=1, offvalue=0,
                             command=command, font=font(9), text_color=P["text"],
                             progress_color=P["accent"], button_color="#FFFFFF",
                             button_hover_color=P["select"], fg_color=P["border"])
    return tk.Checkbutton(parent, text=text, variable=variable, onvalue=1, offvalue=0, command=command,
                          font=tfont(9), bg=P["panel"], fg=P["text"], selectcolor="#FFFFFF",
                          activebackground=P["panel"], anchor="w")


def radio(parent, text, variable, value, command=None):
    if USE_CTK:
        return ctk.CTkRadioButton(parent, text=text, variable=variable, value=value, command=command,
                                  font=font(10, True), text_color=P["text"], fg_color=P["accent"],
                                  border_color=P["border"])
    return tk.Radiobutton(parent, text=text, variable=variable, value=value, command=command,
                          font=tfont(10, True), bg=P["bg"], fg=P["text"], selectcolor="#FFFFFF",
                          activebackground=P["bg"])


def set_text(label, text):
    """Sets the text of a label only when it differs from the text already shown, so polling does not redraw it."""
    if getattr(label, "_shown_text", None) != text:
        label._shown_text = text
        label.configure(text=text)


def grab_later(win, delay_ms, action):
    """Runs action after delay_ms, unless the window is destroyed first: the timer is then cancelled."""
    timer = {"id": None}

    def cancel(event=None):
        if event is not None and event.widget is not win:
            return
        if timer["id"] is not None:
            try:
                win.after_cancel(timer["id"])
            except tk.TclError:
                pass
            timer["id"] = None

    timer["id"] = win.after(delay_ms, action)
    win.bind("<Destroy>", cancel, add="+")


def text_box(parent, height=10, use_mono=False):
    frame = tk.Frame(parent, bg=P["border"])
    scroll = tk.Scrollbar(frame, orient="vertical")
    text = tk.Text(frame, height=height, wrap="word", relief="flat", bd=0, padx=S(8), pady=S(6),
                   bg=P["log_bg"], fg=P["text"], font=tmono(10) if use_mono else tfont(9),
                   yscrollcommand=scroll.set, insertbackground=P["text"], highlightthickness=0)
    scroll.config(command=text.yview)
    text.pack(side="left", fill="both", expand=True, padx=S(1), pady=S(1))
    scroll.pack(side="right", fill="y")
    return frame, text


def fix_width(label, samples, pad=0):
    """Reserves for a label the width of the widest of the texts it will show, so a new text never moves its neighbours."""
    shown = label.cget("text")
    widest = 0
    for sample in samples:
        label.configure(text=sample)
        widest = max(widest, label.winfo_reqwidth())
    label.configure(text=shown)
    return widest + pad


class Led:
    """Round indicator with a caption and a value. samples: every text the value will show; the indicator keeps the width of
    the widest, so the ones next to it stay where they are."""

    def __init__(self, parent, caption, bg, samples=()):
        self.frame = tk.Frame(parent, bg=bg)
        self._fill = None
        self.canvas = tk.Canvas(self.frame, width=S(14), height=S(14), bg=bg, highlightthickness=0)
        self.dot = self.canvas.create_oval(S(2), S(2), S(12), S(12), fill=P["led_off"], outline="")
        self.canvas.grid(row=0, column=0, rowspan=2, padx=(S(0), S(6)))
        self.caption = tk.Label(self.frame, text=caption, bg=bg, fg=P["muted"], font=tfont(7, True))
        self.caption.grid(row=0, column=1, sticky="w")
        self.value = tk.Label(self.frame, text="--", bg=bg, fg=P["text"], font=tfont(9, True))
        self.value.grid(row=1, column=1, sticky="w")
        if samples:
            self.frame.grid_columnconfigure(1, minsize=max(fix_width(self.value, samples), fix_width(self.caption, [caption])))

    def set(self, on, color=None):
        fill = (color or P["ok"]) if on else P["led_off"]
        if fill != self._fill:
            self._fill = fill
            self.canvas.itemconfig(self.dot, fill=fill)

    def text(self, value):
        set_text(self.value, value)


class Lamp:
    """Activity lamp (DATA, ACK, IDLE, ...): lit while the modem reports that indicator."""

    def __init__(self, parent, caption, bg, color):
        self.color = color
        self.label = tk.Label(parent, text=caption, bg=P["led_off"], fg=P["muted"], font=tfont(8, True),
                              width=6, padx=S(4), pady=S(3))
        self.lit = False

    def set(self, on):
        if on == self.lit:
            return
        self.lit = on
        self.label.configure(bg=self.color if on else P["led_off"], fg="#FFFFFF" if on else P["muted"])


class Meter:
    """Bar meter with a caption, a value text and coloured zones. centered=True draws a needle from the middle (AFC)."""

    ZONE = {"green": "#CFEBD9", "yellow": "#F7E6BF", "red": "#F2CFCB"}

    def __init__(self, parent, caption, bg, lo, hi, zones=(), centered=False, width=170, samples=()):
        self.lo, self.hi, self.zones, self.centered = lo, hi, zones, centered
        self.level = None
        self._text = None
        self.frame = tk.Frame(parent, bg=bg)
        self.caption = tk.Label(self.frame, text=caption, bg=bg, fg=P["muted"], font=tfont(7, True))
        self.caption.grid(row=0, column=0, sticky="w")
        self.value = tk.Label(self.frame, text="--", bg=bg, fg=P["text"], font=tfont(9, True))
        self.value.grid(row=0, column=1, sticky="e")
        if samples:                  # the value text never changes the width of the meter
            self.frame.grid_columnconfigure(1, minsize=fix_width(self.value, samples))
        self.canvas = tk.Canvas(self.frame, width=S(width), height=S(12), bg=P["log_bg"], highlightthickness=1,
                                highlightbackground=P["border"])
        self.canvas.grid(row=1, column=0, columnspan=2, sticky="ew", pady=(S(2), 0))
        self.frame.grid_columnconfigure(0, weight=1)
        self.canvas.bind("<Configure>", lambda _e: self._redraw())

    def _frac(self, v):
        return min(1.0, max(0.0, (v - self.lo) / (self.hi - self.lo)))

    def set(self, level, text):
        if level == self.level and text == self._text:
            return
        self.level = level
        self._text = text
        self.value.configure(text=text)
        self._redraw()

    def _redraw(self):
        c = self.canvas
        c.delete("all")
        w = c.winfo_width() or S(170)
        h = c.winfo_height() or S(12)
        for a, b, zone in self.zones:
            c.create_rectangle(self._frac(a) * w, 0, self._frac(b) * w, h, fill=self.ZONE[zone], outline="")
        if self.level is None:
            return
        x = self._frac(self.level) * w
        if self.centered:
            mid = w / 2
            c.create_rectangle(min(mid, x), S(2), max(mid, x), h - S(2), fill=P["accent"], outline="")
            c.create_line(mid, 0, mid, h, fill=P["text"])
        else:
            c.create_rectangle(0, S(2), x, h - S(2), fill=P["accent"], outline="")


class ScrollArea(tk.Frame):
    """Scrollable container. The content keeps its natural size, so on large scales the window scrolls
    instead of growing beyond the screen."""

    def __init__(self, parent, bg):
        super().__init__(parent, bg=bg)
        self.canvas = tk.Canvas(self, bg=bg, highlightthickness=0, bd=0)
        vscroll = tk.Scrollbar(self, orient="vertical", command=self.canvas.yview)
        hscroll = tk.Scrollbar(self, orient="horizontal", command=self.canvas.xview)
        self.canvas.configure(yscrollcommand=vscroll.set, xscrollcommand=hscroll.set)
        self.canvas.grid(row=0, column=0, sticky="nsew")
        self._vscroll, self._hscroll = vscroll, hscroll
        self.grid_rowconfigure(0, weight=1)
        self.grid_columnconfigure(0, weight=1)

        self.content = tk.Frame(self.canvas, bg=bg)
        self._window = self.canvas.create_window((0, 0), window=self.content, anchor="nw")
        self.content.bind("<Configure>", self._update_region)
        self.canvas.bind("<Configure>", self._update_region)
        for widget in (self.canvas, self.content):
            widget.bind("<Enter>", self._wheel_on, add="+")
            widget.bind("<Leave>", self._wheel_off, add="+")
        self.bind("<Destroy>", self._wheel_off, add="+")   # a destroyed area must not keep the global wheel binding

    def _update_region(self, _event=None):
        """Scroll region follows the content; a scrollbar is shown only when the content does not fit.
        Content smaller than the window is stretched to fill it."""
        req_w, req_h = self.content.winfo_reqwidth(), self.content.winfo_reqheight()
        canvas_w, canvas_h = self.canvas.winfo_width(), self.canvas.winfo_height()
        cw, ch = max(req_w, canvas_w), max(req_h, canvas_h)
        self.canvas.itemconfigure(self._window, width=cw, height=ch)
        self.canvas.configure(scrollregion=(0, 0, cw, ch))
        need_v = req_h > canvas_h + 1
        need_h = req_w > canvas_w + 1
        if need_v:
            self._vscroll.grid(row=0, column=1, sticky="ns")
        else:
            self._vscroll.grid_remove()
            self.canvas.yview_moveto(0)
        if need_h:
            self._hscroll.grid(row=1, column=0, sticky="ew")
        else:
            self._hscroll.grid_remove()
            self.canvas.xview_moveto(0)

    def _wheel(self, event):
        if isinstance(event.widget, tk.Text):   # text boxes scroll themselves
            return
        try:
            if event.num == 4 or getattr(event, "delta", 0) > 0:
                self.canvas.yview_scroll(-1, "units")
            elif event.num == 5 or getattr(event, "delta", 0) < 0:
                self.canvas.yview_scroll(1, "units")
        except tk.TclError:
            self._wheel_off()   # the canvas was destroyed; drop the binding

    def _wheel_on(self, _event=None):
        self.canvas.bind_all("<MouseWheel>", self._wheel)
        self.canvas.bind_all("<Button-4>", self._wheel)
        self.canvas.bind_all("<Button-5>", self._wheel)

    def _wheel_off(self, _event=None):
        for seq in ("<MouseWheel>", "<Button-4>", "<Button-5>"):
            self.canvas.unbind_all(seq)


# ---------------------------------------------------------------------- message dialogs
#
# Message and question dialogs are drawn with the console's own widgets, so they look like the rest of the GUI
# (palette, Orbitron font, buttons) on every platform. The functions take the arguments of tkinter.messagebox.

_KIND_COLOUR = {"info": "accent", "warning": "warn", "error": "danger"}


def _dialog(title, text, kind, buttons, parent=None, cancel=None):
    """Modal dialog. buttons: [(caption, value, style), ...]; returns the value of the button pressed.

    Enter chooses the last button, Escape or closing the window chooses cancel (default: the last button's value).
    """
    parent = parent or _dialog_state["root"]
    win = toplevel(parent)
    win.title(title)
    win.resizable(False, False)
    win.transient(parent)
    result = {"value": None, "done": False}
    if cancel is None:
        cancel = buttons[-1][1]

    def choose(value):
        if not result["done"]:
            result["done"] = True
            result["value"] = value
        win.destroy()

    card = panel(win)
    card.pack(fill="both", expand=True, padx=S(14), pady=S(14))
    card.grid_columnconfigure(0, weight=1)
    colour = P[_KIND_COLOUR.get(kind, "accent")]
    tk.Label(card, text=title, bg=P["panel"], fg=colour, font=tfont(10, True), anchor="w").grid(
        row=0, column=0, sticky="ew", padx=S(16), pady=(S(14), S(4)))
    tk.Label(card, text=text, bg=P["panel"], fg=P["text"], font=tfont(9), justify="left", anchor="w",
             wraplength=S(460)).grid(row=1, column=0, sticky="ew", padx=S(16), pady=(S(0), S(12)))
    row = tk.Frame(card, bg=P["panel"])
    row.grid(row=2, column=0, sticky="ew", padx=S(16), pady=(S(0), S(14)))
    for caption, value, style in buttons:
        button(row, caption, lambda v=value: choose(v), style, 110).pack(side="right", padx=(S(6), S(0)))
    win.bind("<Return>", lambda _e: choose(buttons[-1][1]))
    win.bind("<Escape>", lambda _e: choose(cancel))
    win.protocol("WM_DELETE_WINDOW", lambda: choose(cancel))

    win.update_idletasks()
    if parent is not None:
        parent.update_idletasks()
        w, h = win.winfo_reqwidth(), win.winfo_reqheight()
        x = parent.winfo_rootx() + max(0, (parent.winfo_width() - w) // 2)
        y = parent.winfo_rooty() + max(0, (parent.winfo_height() - h) // 3)
        win.geometry(f"+{x}+{y}")

    def grab():
        try:
            win.grab_set()
            win.focus_set()
        except tk.TclError:
            pass
    grab_later(win, 120, grab)
    win.wait_window()
    return result["value"]


def show_info(title, text, parent=None):
    _dialog(title, text, "info", [(t("btn.ok"), None, "primary")], parent)


def show_warning(title, text, parent=None):
    _dialog(title, text, "warning", [(t("btn.ok"), None, "primary")], parent)


def show_error(title, text, parent=None):
    _dialog(title, text, "error", [(t("btn.ok"), None, "primary")], parent)


def ask_yes_no(title, text, parent=None):
    """True for Yes, False for No (also for Escape or closing the window)."""
    return bool(_dialog(title, text, "warning", [(t("btn.no"), False, "secondary"), (t("btn.yes"), True, "primary")],
                        parent, cancel=False))


# ---------------------------------------------------------------------- file dialogs
#
# Open / save / choose-folder dialogs drawn with the console's own widgets (palette, Orbitron font, buttons),
# replacing the native tkinter.filedialog windows. The functions return a path, or "" when cancelled.

def _file_dialog(mode, parent=None, title="", filetypes=None, defaultextension="", initialfile="",
                 initialdir=None):
    """mode: "open", "save" or "dir"."""
    import fnmatch

    parent = parent or _dialog_state["root"]
    win = toplevel(parent)
    win.title(title)
    win.transient(parent)
    win.geometry(window_size(parent, 640, 460))
    win.minsize(*min_size(parent, 480, 360))
    result = {"path": ""}

    start = initialdir or os.path.dirname(initialfile) or os.getcwd()
    if not os.path.isdir(start):
        start = os.path.expanduser("~")
    state = {"dir": os.path.abspath(start), "entries": []}
    ftype_names = [f"{name} ({pat})" for name, pat in (filetypes or [])] or ["*"]
    ftype_var = tk.StringVar(value=ftype_names[0])
    path_var = tk.StringVar()
    name_var = tk.StringVar(value=os.path.basename(initialfile))

    def current_patterns():
        if not filetypes:
            return ["*"]
        idx = ftype_names.index(ftype_var.get()) if ftype_var.get() in ftype_names else 0
        return filetypes[idx][1].split()

    def finish(path):
        result["path"] = path
        win.destroy()

    body = tk.Frame(win, bg=P["bg"])
    body.pack(fill="both", expand=True, padx=S(12), pady=S(12))

    # bottom area first, so it stays visible when the window is small
    bottom = tk.Frame(body, bg=P["bg"])
    bottom.pack(side="bottom", fill="x", pady=(S(10), S(0)))
    bottom.grid_columnconfigure(1, weight=1)

    card = panel(body)
    card.pack(side="top", fill="both", expand=True)
    card.grid_columnconfigure(0, weight=1)
    card.grid_rowconfigure(1, weight=1)

    top = tk.Frame(card, bg=P["panel"])
    top.grid(row=0, column=0, sticky="ew", padx=S(12), pady=(S(12), S(6)))
    top.grid_columnconfigure(1, weight=1)
    up_btn = button(top, "..", lambda: goto(os.path.dirname(state["dir"])), "secondary", 44)
    up_btn.grid(row=0, column=0, padx=(S(0), S(8)))
    path_entry = entry(top, path_var, 400)
    path_entry.grid(row=0, column=1, sticky="ew")
    path_entry.bind("<Return>", lambda _e: goto(path_var.get().strip()))
    button(top, t("btn.home"), lambda: goto(os.path.expanduser("~")), "secondary", 80).grid(
        row=0, column=2, padx=(S(8), S(0)))

    listing = tk.Frame(card, bg=P["border"])
    listing.grid(row=1, column=0, sticky="nsew", padx=S(12), pady=(S(0), S(12)))
    scroll = tk.Scrollbar(listing, orient="vertical")
    box = tk.Listbox(listing, activestyle="none", relief="flat", bd=0, highlightthickness=0,
                     bg=P["log_bg"], fg=P["text"], font=tfont(9), selectbackground=P["select"],
                     selectforeground=P["text"], exportselection=False, yscrollcommand=scroll.set)
    scroll.config(command=box.yview)
    box.pack(side="left", fill="both", expand=True, padx=S(1), pady=S(1))
    scroll.pack(side="right", fill="y")

    def refresh():
        d = state["dir"]
        path_var.set(d)
        try:
            names = sorted(os.listdir(d), key=str.lower)
        except OSError:
            names = []
        dirs = [n for n in names if os.path.isdir(os.path.join(d, n)) and not n.startswith(".")]
        files = []
        if mode != "dir":
            pats = current_patterns()
            files = [n for n in names if os.path.isfile(os.path.join(d, n)) and not n.startswith(".")
                     and any(fnmatch.fnmatch(n.lower(), p.lower()) for p in pats)]
        state["entries"] = [(n, True) for n in dirs] + [(n, False) for n in files]
        box.delete(0, "end")
        for n, is_dir in state["entries"]:
            box.insert("end", f"[ {n} ]" if is_dir else n)
            if is_dir:
                box.itemconfig("end", fg=P["accent"])

    def goto(path):
        path = os.path.abspath(os.path.expanduser(path)) if path else state["dir"]
        if os.path.isdir(path):
            state["dir"] = path
        refresh()

    def selected():
        sel = box.curselection()
        return state["entries"][sel[0]] if sel else None

    def on_select(_e=None):
        item = selected()
        if item and not item[1] and mode != "dir":
            name_var.set(item[0])

    def on_open(_e=None):
        item = selected()
        if item and item[1]:
            goto(os.path.join(state["dir"], item[0]))
        elif item:
            accept()

    def accept():
        if mode == "dir":
            item = selected()
            finish(os.path.join(state["dir"], item[0]) if item and item[1] else state["dir"])
            return
        name = name_var.get().strip()
        if not name:
            return
        full = name if os.path.isabs(name) else os.path.join(state["dir"], name)
        if os.path.isdir(full):
            goto(full)
            name_var.set("")
            return
        if mode == "save":
            if defaultextension and not os.path.splitext(full)[1]:
                full += defaultextension
            if os.path.exists(full) and not ask_yes_no(
                    title, t("msg.overwrite", name=os.path.basename(full)), parent=win):
                return
        elif not os.path.isfile(full):
            return
        finish(full)

    box.bind("<<ListboxSelect>>", on_select)
    box.bind("<Double-Button-1>", on_open)

    if mode != "dir":
        label(bottom, t("file.name"), 8, True, muted=True, bg=P["bg"]).grid(
            row=0, column=0, sticky="w", padx=(S(0), S(8)))
        name_entry = entry(bottom, name_var, 360)
        name_entry.grid(row=0, column=1, sticky="ew")
        name_entry.bind("<Return>", lambda _e: accept())
        if filetypes:
            label(bottom, t("file.type"), 8, True, muted=True, bg=P["bg"]).grid(
                row=1, column=0, sticky="w", padx=(S(0), S(8)), pady=(S(6), S(0)))
            combo(bottom, ftype_var, ftype_names, 360, command=refresh).grid(
                row=1, column=1, sticky="ew", pady=(S(6), S(0)))
        name_entry.focus_set()
    btns = tk.Frame(bottom, bg=P["bg"])
    btns.grid(row=2, column=0, columnspan=2, sticky="ew", pady=(S(10), S(0)))
    action = {"open": t("btn.open"), "save": t("btn.save"), "dir": t("btn.select")}[mode]
    button(btns, action, accept, "primary", 110).pack(side="right")
    button(btns, t("btn.cancel"), lambda: finish(""), "secondary", 110).pack(side="right", padx=S(8))

    win.bind("<Escape>", lambda _e: finish(""))
    win.protocol("WM_DELETE_WINDOW", lambda: finish(""))
    refresh()

    win.update_idletasks()
    if parent is not None:
        parent.update_idletasks()
        w, h = win.winfo_reqwidth(), win.winfo_reqheight()
        x = parent.winfo_rootx() + max(0, (parent.winfo_width() - w) // 2)
        y = parent.winfo_rooty() + max(0, (parent.winfo_height() - h) // 4)
        win.geometry(f"+{max(0, x)}+{max(0, y)}")

    def grab():
        try:
            win.grab_set()
            win.focus_set()
        except tk.TclError:
            pass
    grab_later(win, 120, grab)
    win.wait_window()
    return result["path"]


def ask_save_file(title="", filetypes=None, defaultextension="", initialfile="", initialdir=None, parent=None):
    return _file_dialog("save", parent, title, filetypes, defaultextension, initialfile, initialdir)


def ask_open_file(title="", filetypes=None, initialdir=None, parent=None):
    return _file_dialog("open", parent, title, filetypes, "", "", initialdir)
