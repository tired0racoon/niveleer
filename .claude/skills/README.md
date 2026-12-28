# Skills for working on Niveleer

Rules for contributors and their coding assistants, one folder per skill in the
[Agent Skills](https://agentskills.io) format: a `SKILL.md` whose description tells the
assistant when to load it. Claude Code reads them from `.claude/skills/`; other
assistants can be pointed at this folder.

| Skill | Load it when |
|---|---|
| [`niveleer-clean-room`](niveleer-clean-room/SKILL.md) | implementing or naming a feature, writing UI text or docs, adding a dependency or asset, studying another program: no commercial CAD as a reference, no trademarks, no GPL code, no orientation cube, LGPL linked dynamically |
| [`niveleer-mouse-first`](niveleer-mouse-first/SKILL.md) | adding or changing a command, tool or parameter: everything can be done with the mouse (drag first, typing second), and every command uses the current selection |
| [`niveleer-visual-guidance`](niveleer-visual-guidance/SKILL.md) | adding or changing a command, panel, dialog or setting: the picture first, choices as picture cards, a drawing beside every size field, a live preview, a mouse-workflow hint, a picture icon, plain-language errors |

The policy behind the first skill is `docs/LEGAL.md`; the skills are the working
checklists and must agree with it.
