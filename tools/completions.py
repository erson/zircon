"""Generate installable completions from the built CLI."""
import re
import subprocess
from pathlib import Path

help_text = subprocess.check_output(['bin/zircon', '--help'], text=True)
flags = sorted(set(re.findall(r'--[a-z][a-z_-]*', help_text)))
commands = 'preview worktrees record replay share setup agent mcp serve check init bench pack doctor optimize snapshot rollback reload'
words = ' '.join([commands, *flags])
out = Path('bin/completions')
out.mkdir(exist_ok=True)
(out/'zircon.bash').write_text(f"complete -o default -W '{words}' zircon\n")
(out/'_zircon').write_text(f"#compdef zircon\n_arguments '*:argument:({words})'\n")
(out/'zircon.fish').write_text(f"complete -c zircon -a '{commands}'\n" +
    ''.join(f'complete -c zircon -l {flag[2:]}\n' for flag in flags))
