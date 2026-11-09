# Private narrators

Open CHIM chat and expand **Private narrator**. Create a definition with a name, personality, background, style, voice, and optional profile ID. A blank profile uses the server's default. Saving a definition creates a revision. Choose **Select narrator** to choose which narrator answers.

Use **Talk to narrator** to direct typed chat and push-to-talk to the selected narrator in this game session. Choose **Talk to NPCs** to switch back. **Comment on this scene** explicitly requests a private reply about your current location. Narrator replies use centered audio and a named HUD cue. The full transcript is under **Private narrator**.

A Skyrim save captures the applied narrator checkpoint. Loading that save restores the selection, definition revisions, and the private transcript branch. Provider settings and profile contents are read live. The first save made without a narrator can start with an empty narrator list.

The client records player input before requesting a reply. A narrator reply advances the saved transcript after the audio backend confirms complete output and the reply still belongs to the same load, definition and parent checkpoint. Cancel Reply, switching narrators, and loading a different game invalidate pending replies.

The server uses its configured language, speech recognition and text-to-speech providers. The reply uses the selected narrator's definition and history, plus the authored player background. Typed replies can include a small set of scene facts when the game can safely read them. Push-to-talk uses the definition, history and authored background. Explicit scene commentary requires a current scene. Narrator content stays outside NPC dialogue and memory.
