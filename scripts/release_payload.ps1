# Shared production executables for installer payload, signing and symbol packaging.
$KeelReleaseExecutables = @('keel.exe', 'keel_launcher.exe', 'Keel.AI.exe', 'Keel.Content.exe', 'Keel.Document.exe', 'Keel.Index.exe',
    'Keel.Preview.exe', 'keel_shell.exe', 'keel_integration.exe', 'keel_elevated.exe', 'keel_hotkey_broker.exe')
$KeelReleaseRuntimeDlls = @('lumatext.dll', 'pdfium.dll', 'keel_start_pin.dll')
$KeelReleasePayload = $KeelReleaseExecutables + $KeelReleaseRuntimeDlls
# Content helpers ship with the app so same-version local builds use their
# matching binaries. Separate enhancement-pack release assets remain available.
$KeelContentPackExecutables = @('Keel.Content.exe', 'Keel.Document.exe')
# The AI enhancement pack (the MCP server AI apps connect to), released the same
# way: the keel_ai_pack target writes <build>/ai-pack, key "ai".
$KeelAiPackExecutables = @('Keel.AI.exe')
$KeelPackExecutables = $KeelContentPackExecutables + $KeelAiPackExecutables
$KeelSignedExecutables = @($KeelPackExecutables + $KeelReleaseExecutables | Select-Object -Unique)
