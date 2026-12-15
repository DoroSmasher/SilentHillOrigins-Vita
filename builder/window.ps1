# The builder's window (started by BUILD.bat). Windows Forms, part of every Windows: nothing to download.
# It only collects the choices, shows what the build will contain and runs builder\easy_build.py, whose output it
# shows line by line (through a log file, so the window never waits on the build).
param([string]$Python)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Windows.Forms
Add-Type -AssemblyName System.Drawing
[System.Windows.Forms.Application]::EnableVisualStyles()

$Root = Split-Path -Parent $PSScriptRoot
$Easy = Join-Path $PSScriptRoot 'easy_build.py'
$Work = Join-Path $Root 'work'
$Log = Join-Path $Root 'work\build_window.log'

function Invoke-Detect([string]$File) {
    $a = @('-u', $Easy, '--detect')
    if ($File) { $a += $File }
    $out = & $Python @a 2>$null | Out-String
    try { return $out | ConvertFrom-Json } catch { return $null }
}

# ---- the form ----
$form = New-Object System.Windows.Forms.Form
$form.Text = 'Silent Hill Origins for PS Vita - build'
$form.Size = New-Object System.Drawing.Size(720, 770)
$form.StartPosition = 'CenterScreen'
$form.FormBorderStyle = 'FixedSingle'
$form.MaximizeBox = $false
$font = New-Object System.Drawing.Font('Segoe UI', 9)
$bold = New-Object System.Drawing.Font('Segoe UI', 9, [System.Drawing.FontStyle]::Bold)
$form.Font = $font

function New-Label($text, $x, $y, $w, $h, $f) {
    $l = New-Object System.Windows.Forms.Label
    $l.Text = $text; $l.Location = New-Object System.Drawing.Point($x, $y); $l.Size = New-Object System.Drawing.Size($w, $h)
    if ($f) { $l.Font = $f }
    $form.Controls.Add($l); return $l
}
function New-Box($x, $y, $w) {
    $t = New-Object System.Windows.Forms.TextBox
    $t.Location = New-Object System.Drawing.Point($x, $y); $t.Size = New-Object System.Drawing.Size($w, 23); $t.ReadOnly = $true
    $form.Controls.Add($t); return $t
}
function New-Button($text, $x, $y, $w) {
    $b = New-Object System.Windows.Forms.Button
    $b.Text = $text; $b.Location = New-Object System.Drawing.Point($x, $y); $b.Size = New-Object System.Drawing.Size($w, 27)
    $form.Controls.Add($b); return $b
}
function New-Check($text, $note, $y) {
    $c = New-Object System.Windows.Forms.CheckBox
    $c.Text = $text; $c.Font = $bold; $c.Location = New-Object System.Drawing.Point(24, $y); $c.Size = New-Object System.Drawing.Size(660, 22)
    $form.Controls.Add($c)
    New-Label $note 42 ($y + 22) 640 32 $null | Out-Null
    return $c
}

New-Label '1. Your PSP image (required): Silent Hill Origins, USA, ULUS10285, .iso' 12 12 680 20 $bold | Out-Null
$pspBox = New-Box 12 34 560
$pspBox.TabStop = $false
$pspBrowse = New-Button 'Choose...' 580 32 110
$pspNote = New-Label '' 12 60 680 20 $null

New-Label '2. Your PS2 image (optional): Silent Hill Origins, USA (SLUS-21731) or Europe (SLES-55147), .iso' 12 90 680 20 $bold | Out-Null
$ps2Box = New-Box 12 112 450
$ps2Box.TabStop = $false
$ps2Browse = New-Button 'Choose...' 470 110 110
$ps2Clear = New-Button 'None' 588 110 102
$ps2Note = New-Label '' 12 138 680 20 $null

New-Label '3. What to take from the PS2 version (needs the PS2 image):' 12 166 680 20 $bold | Out-Null
$cTravis = New-Check 'PS2 Travis and weapons' 'Travis in the PS2 model, every costume, Travis carrying Alessa, the guns and the hand weapons.' 188
$cMonsters = New-Check 'PS2 monsters' 'The nurses, Momma, the straight jackets, Flauros, Ariel, the Butcher, Caliban, Carrion Mother, Carrion, Two-Back, Sad Daddy, the Invisible Man.' 248
$cCutscene = New-Check 'PS2 cutscene characters' 'Kaufman, Lisa, Alessa, Dahlia, Dr Grady and young Travis, with their fingers and faces.' 308
$cMovies = New-Check 'PS2 movies in HD' 'The story movies at 960x544 from the PS2 disc, with the PSP sound and subtitles. Downloads FFmpeg (114 MB) once; slow (tens of minutes); about 206 MB on the Vita.' 368

New-Label 'This build will contain:' 12 432 680 20 $bold | Out-Null
$summary = New-Label '' 24 454 670 76 $null

$build = New-Button 'Build' 12 536 160
$build.Font = $bold
$open = New-Button 'Open the result folder' 180 536 180
$open.Enabled = $false
$status = New-Label '' 370 541 320 20 $null

$logBox = New-Object System.Windows.Forms.TextBox
$logBox.Multiline = $true; $logBox.ScrollBars = 'Vertical'; $logBox.ReadOnly = $true; $logBox.WordWrap = $false
$logBox.Font = New-Object System.Drawing.Font('Consolas', 8.5)
$logBox.Location = New-Object System.Drawing.Point(12, 572); $logBox.Size = New-Object System.Drawing.Size(680, 150)
$form.Controls.Add($logBox)

$script:changedCode = $false   # the PSP image's game code is not the original one
$checks = @($cTravis, $cMonsters, $cCutscene, $cMovies)

function Update-Form {
    $hasPsp = [bool]$pspBox.Text
    $hasPs2 = [bool]$ps2Box.Text
    foreach ($c in $checks) { $c.Enabled = $hasPs2 }
    $ps2Clear.Enabled = $hasPs2
    $art = Test-Path (Join-Path $Root 'livearea_art.zip')
    $lines = @()
    if ($hasPsp) { $lines += '- the game, from ' + [System.IO.Path]::GetFileName($pspBox.Text) } else { $lines += '- (choose your PSP image first)' }
    $lines += '- LiveArea pictures: ' + $(if ($art) { 'from livearea_art.zip' } else { 'placeholders (put livearea_art.zip next to BUILD.bat for the real ones)' })
    $p = @(); foreach ($c in @($cTravis, $cMonsters, $cCutscene)) { if ($hasPs2 -and $c.Checked) { $p += $c.Text } }
    $lines += '- models: ' + $(if ($p.Count) { ($p -join ', ') + '; the rest from the PSP' } else { 'all from the PSP version' })
    $lines += '- movies: ' + $(if ($hasPs2 -and $cMovies.Checked) { 'the PS2 movies in HD' } else { 'the PSP movies' })
    $summary.Text = $lines -join "`r`n"
    $build.Enabled = $hasPsp -and -not $script:running
}

function Set-Image([string]$file, [string]$want) {
    $d = Invoke-Detect $file
    if ($want -eq 'psp') {
        if ($d -and ($d.psp.Count -or $d.'psp-data'.Count -or $d.'psp-modified'.Count)) {
            $pspBox.Text = $file
            $script:changedCode = [bool]$d.'psp-modified'.Count
            $pspNote.Text = if ($d.psp.Count) { 'OK: Silent Hill Origins, PSP, USA.' }
                elseif ($d.'psp-data'.Count) { 'OK: Silent Hill Origins, PSP, USA, with changed texts (a translation).' }
                else { 'Modified USA image: its game code is changed. It may not work (you are asked before the build).' }
        }
        else { $pspNote.Text = 'Not the right image: ' + [System.IO.Path]::GetFileName($file) + ' (needs PSP, USA, ULUS10285).' }
    } else {
        if ($d -and $d.ps2.Count) { $ps2Box.Text = $file; $ps2Note.Text = 'OK: Silent Hill Origins, PS2.'; foreach ($c in $checks) { $c.Checked = $true } }
        else { $ps2Note.Text = 'Not the right image: ' + [System.IO.Path]::GetFileName($file) + ' (needs PS2, SLUS-21731 or SLES-55147).' }
    }
    Update-Form
}

function Select-Iso([string]$title) {
    $dlg = New-Object System.Windows.Forms.OpenFileDialog
    $dlg.Title = $title; $dlg.Filter = 'Disc images (*.iso)|*.iso'; $dlg.InitialDirectory = $Root
    if ($dlg.ShowDialog($form) -eq 'OK') { return $dlg.FileName }
    return $null
}

$pspBrowse.Add_Click({ $f = Select-Iso 'Your PSP image (USA, ULUS10285)'; if ($f) { Set-Image $f 'psp' } })
$ps2Browse.Add_Click({ $f = Select-Iso 'Your PS2 image (USA SLUS-21731 or Europe SLES-55147)'; if ($f) { Set-Image $f 'ps2' } })
$ps2Clear.Add_Click({ $ps2Box.Text = ''; $ps2Note.Text = 'No PS2 image: the PSP models and movies.'; foreach ($c in $checks) { $c.Checked = $false }; Update-Form })
foreach ($c in $checks) { $c.Add_CheckedChanged({ Update-Form }) }
$open.Add_Click({ Start-Process explorer.exe (Join-Path $Work 'FOR_VITA') })

# ---- running the build ----
$script:running = $false
$script:proc = $null
$script:pos = 0
$timer = New-Object System.Windows.Forms.Timer
$timer.Interval = 400

function Read-Log {
    if (-not (Test-Path $Log)) { return }
    $fs = [System.IO.File]::Open($Log, 'Open', 'Read', 'ReadWrite')
    try {
        if ($fs.Length -gt $script:pos) {
            $fs.Seek($script:pos, 'Begin') | Out-Null
            $buf = New-Object byte[] ($fs.Length - $script:pos)
            $n = $fs.Read($buf, 0, $buf.Length); $script:pos += $n
            $text = [System.Text.Encoding]::UTF8.GetString($buf, 0, $n) -replace "`r?`n", "`r`n"
            $logBox.AppendText($text)
        }
    } finally { $fs.Close() }
}

$timer.Add_Tick({
    Read-Log
    if ($script:proc -and $script:proc.HasExited) {
        $timer.Stop(); Read-Log
        $script:running = $false
        foreach ($x in @($pspBrowse, $ps2Browse)) { $x.Enabled = $true }
        Update-Form
        if ($script:proc.ExitCode -eq 0) {
            $status.Text = 'Done. Copy the files as WHAT_IS_INSIDE.txt says.'; $open.Enabled = $true
        } else {
            $status.Text = 'Failed: see the last lines above.'
        }
    }
})

$build.Add_Click({
    $args2 = @('-u', ('"' + $Easy + '"'), '--psp', ('"' + $pspBox.Text + '"'))
    if ($script:changedCode) {
        $r = [System.Windows.Forms.MessageBox]::Show($form, "The game code in this image is not the original one (a translation or a patch).`r`n`r`nThis port is made for the original USA version. The build may stop, or the game may crash or misbehave.`r`n`r`nBuild it anyway?", 'Modified image', 'YesNo', 'Warning')
        if ($r -ne 'Yes') { return }
        $args2 += '--allow-modified'
    }
    if ($ps2Box.Text) {
        $g = @(); if ($cTravis.Checked) { $g += 'travis' }; if ($cMonsters.Checked) { $g += 'monsters' }; if ($cCutscene.Checked) { $g += 'cutscene' }
        $args2 += @('--ps2', ('"' + $ps2Box.Text + '"'), '--groups', $(if ($g.Count) { $g -join ',' } else { '""' }))
        if ($cMovies.Checked) { $args2 += '--hd-movies' }
    }
    New-Item -ItemType Directory -Force -Path $Work | Out-Null
    Set-Content -LiteralPath $Log -Value '' -NoNewline
    $script:pos = 0; $logBox.Clear(); $open.Enabled = $false; $status.Text = 'Building... (the window may be left alone)'
    $script:running = $true
    foreach ($x in @($pspBrowse, $ps2Browse, $ps2Clear, $build) + $checks) { $x.Enabled = $false }
    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = $env:ComSpec
    $psi.Arguments = '/d /s /c ""' + $Python + '" ' + ($args2 -join ' ') + ' > "' + $Log + '" 2>&1"'
    $psi.UseShellExecute = $false; $psi.CreateNoWindow = $true; $psi.WorkingDirectory = $Root
    $psi.EnvironmentVariables['PYTHONIOENCODING'] = 'utf-8'
    $script:proc = [System.Diagnostics.Process]::Start($psi)
    $timer.Start()
})

$form.Add_FormClosing({
    param($sender, $e)
    if ($script:running) {
        $r = [System.Windows.Forms.MessageBox]::Show($form, 'The build is still running. Stop it and close?', 'Build', 'YesNo', 'Warning')
        if ($r -ne 'Yes') { $e.Cancel = $true; return }
        try { & taskkill.exe /T /F /PID $script:proc.Id | Out-Null } catch {}
    }
})

# ---- start: the images next to BUILD.bat ----
$found = Invoke-Detect $null
$usable = @(); if ($found) { $usable = @($found.psp) + @($found.'psp-data') + @($found.'psp-modified') | Where-Object { $_ } }
if (@($usable).Count) { Set-Image @($usable)[0] 'psp' } else { $pspNote.Text = 'Choose your image, or put it next to BUILD.bat and start again.' }
if ($found -and $found.ps2.Count) { Set-Image $found.ps2[0] 'ps2' } else { $ps2Note.Text = 'No PS2 image: the PSP models and movies.' }
Update-Form
$form.Add_Shown({ $build.Focus() | Out-Null })
if ($env:SHO_WINDOW_SHOT) {   # a picture of the window for checking its layout, without running anything
    $form.Show(); [System.Windows.Forms.Application]::DoEvents()
    $bmp = New-Object System.Drawing.Bitmap($form.Width, $form.Height); $form.DrawToBitmap($bmp, $form.ClientRectangle)
    $bmp.Save($env:SHO_WINDOW_SHOT); $form.Close(); return
}
[void]$form.ShowDialog()
