"""Run the QEMU GTK console with a process-local VTE paste shortcut."""
import os
from pathlib import Path
import sys


BINDINGS = """
@binding-set long-serial {
    bind "<ctrl><shift>v" { "paste-clipboard" () };
}
vte-terminal {
    -gtk-key-bindings: long-serial;
}
"""


def main(command: list[str]) -> None:
    # GTK 3 reads user CSS from XDG_CONFIG_HOME. Keep the original theme and settings.
    home = Path(os.environ.get("XDG_CONFIG_HOME") or Path.home() / ".config").absolute()
    original = home / "gtk-3.0" / "gtk.css"
    css = f'@import url("{original.as_uri()}");\n' if original.is_file() else ""
    config = Path("build/window-config").absolute()
    gtk = config / "gtk-3.0"
    gtk.mkdir(parents=True, exist_ok=True)
    (gtk / "gtk.css").write_text(css + BINDINGS, encoding="utf-8")

    os.environ["XDG_CONFIG_HOME"] = str(config)
    os.environ["XDG_CONFIG_DIRS"] = f"{home}:{os.environ.get('XDG_CONFIG_DIRS') or '/etc/xdg'}"
    os.execvp(command[0], command)


if __name__ == "__main__":
    main(sys.argv[1:])
