# Dump the texts of the AAC A2DP settings window (UI Automation) to %TEMP%\aac-uia.txt.
# The window must be open.
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes
$out = Join-Path $env:TEMP 'aac-uia.txt'
$root = [System.Windows.Automation.AutomationElement]::RootElement
$cond = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, 'AAC A2DP Driver')
$win = $root.FindFirst([System.Windows.Automation.TreeScope]::Children, $cond)
if (-not $win) { 'window not found' | Out-File $out -Encoding utf8; return }
$r = $win.Current.BoundingRectangle
$lines = @("window $([int]$r.Width)x$([int]$r.Height)")
$texts = $win.FindAll([System.Windows.Automation.TreeScope]::Descendants,
    (New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ControlTypeProperty, [System.Windows.Automation.ControlType]::Text)))
foreach ($t in $texts) { if ($t.Current.Name) { $lines += $t.Current.Name } }
$lines | Out-File $out -Encoding utf8
