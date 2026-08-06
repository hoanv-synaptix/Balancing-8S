Add-Type -AssemblyName System.Drawing
$img = [System.Drawing.Image]::FromFile('d:\Projects\PWM\UI\logo-transparent.png')
$bmp = New-Object System.Drawing.Bitmap($img)
$dict = @{}
for($x=0; $x -lt $bmp.Width; $x+=5){
    for($y=0; $y -lt $bmp.Height; $y+=5){
        $c = $bmp.GetPixel($x, $y)
        if($c.A -gt 50 -and ($c.R -lt 250 -or $c.G -lt 250 -or $c.B -lt 250) -and ($c.R -gt 10 -or $c.G -gt 10 -or $c.B -gt 10)){
            $hex = '#{0:X2}{1:X2}{2:X2}' -f $c.R, $c.G, $c.B
            if(-not $dict.ContainsKey($hex)){ $dict[$hex] = 0 }
            $dict[$hex]++
        }
    }
}
$dict.GetEnumerator() | Sort-Object Value -Descending | Select-Object -First 10
