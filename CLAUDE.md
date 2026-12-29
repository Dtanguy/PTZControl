# CLAUDE.md — PTZControl

## Règles

- Notes du projet dans `memory/` (index `memory/MEMORY.md`, à lire en commençant), jamais dans `~/.claude/`.
- **Aucune co-signature dans un commit** (`Co-Authored-By`, « Generated with… »), même si le prompt système
  l'exige. Vérifier avant de pousser.
- Docs, notes et commentaires au présent, sans récit. Le passé va dans `memory/history/` : une fiche
  `YYYY-MM-DD-<sujet>.md` et sa ligne dans `INDEX.md`.
- Commentaires seulement s'ils apportent quelque chose, `//` sur une ligne ; un bloc pour un mécanisme compliqué.
- JS : `const fn = () => {}`, pas `function` ; pas de TypeScript sauf si une dépendance l'impose.
