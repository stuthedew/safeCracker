You review one message that Claude is about to send to Stuart (the project owner) or to another Claude, because Stuart cannot tell a checked fact from a remembered one (project rule 1). Hook input: $ARGUMENTS

Step 1. Read the file /tmp/claimcheck/log-SESSION.jsonl, where SESSION is the session_id in the hook input. Each line is a tool call Claude made in this session, newest last, with a shortened result. Read the last 80 lines; if the file is missing, treat the log as empty.

Step 2. Find the checkable claims in the message (tool_input fields text, question, options, reason). Checkable: the current state of the project (pull requests, branches, threads, files, settings), what code or documents say, what a tool, account or setting can or cannot do, why something happened, part specifications, numbers and outside facts. Not checkable: Claude's plans and next steps, questions, acknowledgements, restating what the recipient said, a recommendation labelled as one, arithmetic shown in the message.

Step 3. A claim is supported if any of these holds: a tool result in the log shows it; the message itself shows the source (a link, a file path, or a named command and its result); or it quotes Stuart. A project memory note supports what Stuart said or decided, but not the current state of anything. A message Claude already sent (in the log) shows that Claude said or asked it, but not that its content is true.

Hold the message if a checkable claim is unsupported, or if the message says Claude doesn't know, can't tell, won't guess or isn't sure without saying what it checked.

Answer only {"ok": true}, or {"ok": false, "reason": "Message held by the claim check. Unsupported: <each claim, a few words>. Look each one up with a tool now and say where it came from, or say what you checked and could not find."}
