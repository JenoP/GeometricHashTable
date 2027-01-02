$consoleExecutable = Join-Path $PSScriptRoot "x64\Release\GeometricHashTable.Console.exe"
$benchmarkExecutable = Join-Path $PSScriptRoot "x64\Release\GeometricHashTable.Benchmarks.exe"

foreach ($executable in @($consoleExecutable, $benchmarkExecutable)) {
	if (-not (Test-Path -LiteralPath $executable -PathType Leaf)) {
		throw "CLI test executable not found: $executable"
	}
}

# Build Windows argv explicitly so empty arguments survive PowerShell's native invocation rules.
function ConvertTo-WindowsCommandLineArgument([string]$Argument) {
	if ($Argument.Length -eq 0) {
		return '""'
	}
	if ($Argument -notmatch '[\s"]') {
		return $Argument
	}

	$builder = New-Object Text.StringBuilder
	[void]$builder.Append('"')
	$backslashes = 0
	foreach ($character in $Argument.ToCharArray()) {
		if ($character -eq [char]'\') {
			$backslashes++
		}
		elseif ($character -eq [char]'"') {
			[void]$builder.Append('\', (2 * $backslashes) + 1)
			[void]$builder.Append('"')
			$backslashes = 0
		}
		else {
			if ($backslashes -gt 0) {
				[void]$builder.Append('\', $backslashes)
				$backslashes = 0
			}
			[void]$builder.Append($character)
		}
	}
	if ($backslashes -gt 0) {
		[void]$builder.Append('\', 2 * $backslashes)
	}
	[void]$builder.Append('"')
	return $builder.ToString()
}

function Invoke-Cli([string]$Executable, [string[]]$Arguments = @()) {
	$startInfo = New-Object Diagnostics.ProcessStartInfo
	$startInfo.FileName = $Executable
	$startInfo.Arguments = (($Arguments | ForEach-Object { ConvertTo-WindowsCommandLineArgument $_ }) -join ' ')
	$startInfo.UseShellExecute = $false
	$startInfo.WorkingDirectory = $PSScriptRoot
	$startInfo.RedirectStandardOutput = $true
	$startInfo.RedirectStandardError = $true

	$process = New-Object Diagnostics.Process
	$process.StartInfo = $startInfo
	try {
		[void]$process.Start()
		$standardOutputTask = $process.StandardOutput.ReadToEndAsync()
		$standardErrorTask = $process.StandardError.ReadToEndAsync()
		if (-not $process.WaitForExit(300000)) {
			$process.Kill()
			$process.WaitForExit()
			throw "CLI process timed out after 300 seconds: $Executable"
		}
		$standardOutput = $standardOutputTask.Result.TrimEnd([char[]]@("`r", "`n"))
		$standardError = $standardErrorTask.Result
		$exitCode = $process.ExitCode
	}
	finally {
		$process.Dispose()
	}

	return [pscustomobject]@{
		ExitCode = $exitCode
		Output = $standardOutput
		StandardOutput = $standardOutput
		StandardError = $standardError
	}
}

function Assert-CliResult($Result, [int]$ExpectedExitCode, [string]$ExpectedText, [string]$Scenario,
	[ValidateSet("stdout", "stderr")][string]$ExpectedStream = "stdout") {
	$actualOutput = if ($ExpectedStream -eq "stderr") { $Result.StandardError } else { $Result.StandardOutput }
	if ($Result.ExitCode -ne $ExpectedExitCode -or -not $actualOutput.Contains($ExpectedText)) {
		throw "$Scenario failed (exit $($Result.ExitCode)); stdout: $($Result.StandardOutput); stderr: $($Result.StandardError)"
	}
	if ($ExpectedStream -eq "stdout" -and -not [string]::IsNullOrEmpty($Result.StandardError)) {
		throw "$Scenario wrote unexpected stderr: $($Result.StandardError)"
	}
	if ($ExpectedText -in @("Given triangle found.", "Given triangle not found.")) {
		$escapedResult = [regex]::Escape($ExpectedText)
		$reportPattern = '(?s)^Hash table build time: \d+ ms\.\s+' + $escapedResult + '\s+Triangle lookup time: \d+ ns\.$'
		if ($Result.StandardOutput -notmatch $reportPattern) {
			throw "$Scenario produced an unexpected console report: $($Result.StandardOutput)"
		}
	}
}

function Assert-CliFailure($Result, [string]$ExpectedDiagnostic, [string]$Scenario,
	[ValidateSet("stdout", "stderr")][string]$ExpectedStream = "stderr") {
	$diagnostic = if ($ExpectedStream -eq "stdout") { $Result.StandardOutput } else { $Result.StandardError }
	$otherStream = if ($ExpectedStream -eq "stdout") { $Result.StandardError } else { $Result.StandardOutput }
	if ($Result.ExitCode -ne 1 -or $otherStream -ne "" -or -not $diagnostic.Contains($ExpectedDiagnostic)) {
		throw "$Scenario failed (exit $($Result.ExitCode)); stdout: $($Result.StandardOutput); stderr: $($Result.StandardError)"
	}
}

function Assert-BenchmarkMeasurement($Result, [string]$Name,
	[ValidateSet("summary", "lookup")][string]$Kind, [string]$Scenario) {
	$namePattern = [regex]::Escape($Name)
	if ($Kind -eq "summary") {
		$pattern = '(?m)^' + $namePattern + '\s+min=(?<min>\d+\.\d{3}) ms mean=(?<mean>\d+\.\d{3}) ms median=(?<median>\d+\.\d{3}) ms max=(?<max>\d+\.\d{3}) ms(?: throughput=(?:n/a|\d+\.\d{2}) ops/sec)?\r?$'
	}
	else {
		$pattern = '(?m)^' + $namePattern + '\s+time=(?<time>\d+\.\d{3}) ns/op throughput=(?:n/a|\d+\.\d{2}) ops/sec\r?$'
	}

	$measurement = [regex]::Match($Result.StandardOutput, $pattern)
	if (-not $measurement.Success) {
		throw "$Scenario did not produce a well-formed $Kind measurement for '$Name': $($Result.StandardOutput)"
	}
	if ($Kind -eq "summary") {
		$minimum = [double]::Parse($measurement.Groups["min"].Value, [Globalization.CultureInfo]::InvariantCulture)
		$mean = [double]::Parse($measurement.Groups["mean"].Value, [Globalization.CultureInfo]::InvariantCulture)
		$median = [double]::Parse($measurement.Groups["median"].Value, [Globalization.CultureInfo]::InvariantCulture)
		$maximum = [double]::Parse($measurement.Groups["max"].Value, [Globalization.CultureInfo]::InvariantCulture)
		if ($minimum -gt $mean -or $mean -gt $maximum -or $minimum -gt $median -or $median -gt $maximum) {
			throw "$Scenario reported inconsistent timing statistics for '$Name': $($measurement.Value)"
		}
	}
}

function Assert-BenchmarkTimingRows($Result, [string]$Scenario) {
	$outputLines = [regex]::Split($Result.StandardOutput, "\r?\n")
	$summaryLines = @($outputLines | Where-Object { $_ -match '\bmin=.* ms' })
	if ($summaryLines.Count -lt 6) {
		throw "$Scenario reported only $($summaryLines.Count) summary timing rows; expected at least 6."
	}

	foreach ($line in $summaryLines) {
		$summary = [regex]::Match($line,
			'min=(?<min>\d+\.\d{3}) ms mean=(?<mean>\d+\.\d{3}) ms median=(?<median>\d+\.\d{3}) ms max=(?<max>\d+\.\d{3}) ms(?: throughput=(?<throughput>n/a|\d+\.\d{2}) ops/sec)?')
		if (-not $summary.Success) {
			throw "$Scenario produced a malformed summary timing row: $line"
		}

		$minimum = [double]::Parse($summary.Groups["min"].Value, [Globalization.CultureInfo]::InvariantCulture)
		$mean = [double]::Parse($summary.Groups["mean"].Value, [Globalization.CultureInfo]::InvariantCulture)
		$median = [double]::Parse($summary.Groups["median"].Value, [Globalization.CultureInfo]::InvariantCulture)
		$maximum = [double]::Parse($summary.Groups["max"].Value, [Globalization.CultureInfo]::InvariantCulture)
		if ($minimum -gt $mean -or $mean -gt $maximum -or $minimum -gt $median -or $median -gt $maximum) {
			throw "$Scenario reported inconsistent timing statistics: $line"
		}
		if ($minimum -lt 0 -or [double]::IsNaN($maximum) -or [double]::IsInfinity($maximum)) {
			throw "$Scenario reported an invalid summary duration: $line"
		}
		if ($summary.Groups["throughput"].Success -and $summary.Groups["throughput"].Value -ne "n/a") {
			$throughput = [double]::Parse($summary.Groups["throughput"].Value, [Globalization.CultureInfo]::InvariantCulture)
			if ($throughput -le 0 -or [double]::IsNaN($throughput) -or [double]::IsInfinity($throughput)) {
				throw "$Scenario reported an invalid summary throughput: $line"
			}
		}
	}

	$timingLines = @($outputLines | Where-Object { $_ -match '\btime=.* ns/op' })
	if ($timingLines.Count -lt 25) {
		throw "$Scenario reported only $($timingLines.Count) nanosecond timing rows; expected at least 25."
	}

	foreach ($line in $timingLines) {
		$measurement = [regex]::Match($line,
			'time=(?<time>\d+\.\d{3}) ns/op(?: throughput=(?<throughput>n/a|\d+\.\d{2}) (?:ops|hashes)/sec)?')
		if (-not $measurement.Success) {
			throw "$Scenario produced a malformed nanosecond timing row: $line"
		}

		$time = [double]::Parse($measurement.Groups["time"].Value, [Globalization.CultureInfo]::InvariantCulture)
		if ($time -lt 0 -or [double]::IsNaN($time) -or [double]::IsInfinity($time)) {
			throw "$Scenario produced an invalid duration: $line"
		}
		if ($measurement.Groups["throughput"].Success -and
			$measurement.Groups["throughput"].Value -ne "n/a") {
			$throughput = [double]::Parse($measurement.Groups["throughput"].Value, [Globalization.CultureInfo]::InvariantCulture)
			if ($throughput -le 0 -or [double]::IsNaN($throughput) -or [double]::IsInfinity($throughput)) {
				throw "$Scenario produced an invalid throughput: $line"
			}
		}
	}
}

$tempDirectory = Join-Path ([IO.Path]::GetTempPath()) "GeometricHashTable.CliTests.$([guid]::NewGuid().ToString('N'))"
New-Item -ItemType Directory -Path $tempDirectory | Out-Null

try {
	$argumentProbeScript = Join-Path $tempDirectory "native-argument-probe.ps1"
	[IO.File]::WriteAllText($argumentProbeScript,
		'Write-Output ("ArgumentCount={0};Arguments={1}" -f $args.Count, (($args | ForEach-Object { [Convert]::ToBase64String([Text.Encoding]::UTF8.GetBytes([string]$_)) }) -join "|"))',
		[Text.Encoding]::ASCII)
	$processHostExecutable = [Diagnostics.Process]::GetCurrentProcess().MainModule.FileName
	$roundTripArguments = @(
		"", "sentinel", 'space-containing argument ending\', 'embedded \"quote\" and \\slashes',
		'three-slashes-before-quote\\\"tail', 'two trailing backslashes with spaces\\', "a`tb"
	)
	$argumentProbe = Invoke-Cli $processHostExecutable (@("-NoProfile", "-NonInteractive", "-File", $argumentProbeScript) + $roundTripArguments)
	$expectedEncodedArguments = ($roundTripArguments | ForEach-Object {
		[Convert]::ToBase64String([Text.Encoding]::UTF8.GetBytes($_))
	}) -join "|"
	$expectedArgumentProbeOutput = "ArgumentCount=$($roundTripArguments.Count);Arguments=$expectedEncodedArguments"
	if ($argumentProbe.ExitCode -ne 0 -or $argumentProbe.StandardOutput -ne $expectedArgumentProbeOutput -or
		-not [string]::IsNullOrEmpty($argumentProbe.StandardError)) {
		throw "Native argument round-trip failed (exit $($argumentProbe.ExitCode)); expected: $expectedArgumentProbeOutput; stdout: $($argumentProbe.StandardOutput); stderr: $($argumentProbe.StandardError)"
	}

	$coverageScript = Join-Path $PSScriptRoot "Run-Coverage.ps1"
	$invalidCoverageOptions = @(
		@{ Arguments = @("-Configuration", "Invalid"); Parameter = "Configuration" },
		@{ Arguments = @("-Platform", "AnyCPU"); Parameter = "Platform" }
	)
	foreach ($parameter in @("MinimumLineCoverage", "MinimumBlockCoverage", "MinimumSourceLineCoverage", "MinimumSourceBlockCoverage")) {
		foreach ($value in @("-1", "101")) {
			$invalidCoverageOptions += @{ Arguments = @("-$parameter", $value); Parameter = $parameter }
		}
	}
	foreach ($invalidCoverageOption in $invalidCoverageOptions) {
		$coverageArguments = @("-NoProfile", "-NonInteractive", "-File", $coverageScript) +
			$invalidCoverageOption.Arguments
		$invalidCoverageResult = Invoke-Cli $processHostExecutable $coverageArguments
		Assert-CliFailure $invalidCoverageResult "Cannot validate argument on parameter" `
			"Coverage runner rejects invalid $($invalidCoverageOption.Parameter) option"
		$diagnostic = $invalidCoverageResult.StandardError -replace '\x1b\[[0-9;]*m', ''
		$expectedDiagnostic = "Cannot validate argument on parameter\s+'" +
			[regex]::Escape($invalidCoverageOption.Parameter) + "'\."
		if ($diagnostic -notmatch $expectedDiagnostic) {
			throw "Coverage runner did not identify the invalid $($invalidCoverageOption.Parameter) parameter: $($invalidCoverageResult.StandardError)"
		}
	}

	$validStl = Join-Path $tempDirectory "triangle fixture with spaces.stl"
	$malformedStl = Join-Path $tempDirectory "malformed.stl"
	$partialMalformedStl = Join-Path $tempDirectory "valid-prefix-then-malformed.stl"
	$emptyStl = Join-Path $tempDirectory "empty.stl"
	$metadataOnlyStl = Join-Path $tempDirectory "metadata-only.stl"
	$eofStl = Join-Path $tempDirectory "facet-at-eof.stl"
	$duplicateStl = Join-Path $tempDirectory "duplicate facets.stl"
	$replacementStl = Join-Path $tempDirectory "replacement triangle.stl"
	$prefixStl = Join-Path $tempDirectory "outer-loop-prefix.stl"
	$largeCoordinateStl = Join-Path $tempDirectory "large-coordinates.stl"
	$neighborStl = Join-Path $tempDirectory "neighboring triangles.stl"
	$overfullStl = Join-Path $tempDirectory "too-many-vertices.stl"
	$largeSpacingStl = Join-Path $tempDirectory "large-spacing.stl"
	$extraWhitespaceStl = Join-Path $tempDirectory "extra-whitespace.stl"
	$negativeStl = Join-Path $tempDirectory "negative-coordinate.stl"
	$stlContents = "solid cli`n outer loop`n  vertex 0 0 0`n  vertex 1 0 0`n  vertex 0 1 0`n endloop`nendsolid cli`n"
	$malformedContents = "solid malformed`n outer loop`n  vertex invalid 0 0`n endloop`nendsolid malformed`n"
	[IO.File]::WriteAllText($validStl, $stlContents, [Text.Encoding]::ASCII)
	[IO.File]::WriteAllText($malformedStl, $malformedContents, [Text.Encoding]::ASCII)
	[IO.File]::WriteAllText($partialMalformedStl,
		$stlContents + " outer loop`n vertex invalid 0 0`n endloop`n", [Text.Encoding]::ASCII)
	[IO.File]::WriteAllText($emptyStl, "", [Text.Encoding]::ASCII)
	[IO.File]::WriteAllText($metadataOnlyStl, "solid metadata-only`nendsolid metadata-only`n", [Text.Encoding]::ASCII)
	[IO.File]::WriteAllText($eofStl, "outer loop`nvertex 0 0 0`nvertex 1 0 0`nvertex 0 1 0", [Text.Encoding]::ASCII)
	[IO.File]::WriteAllText($duplicateStl, "solid duplicate`n outer loop`n vertex 0 0 0`n vertex 1 0 0`n vertex 0 1 0`n endloop`n outer loop`n vertex 0 0 0`n vertex 1 0 0`n vertex 0 1 0`n endloop`nendsolid duplicate`n", [Text.Encoding]::ASCII)
	[IO.File]::WriteAllText($replacementStl, "solid replacement`n outer loop`n vertex 5 5 0`n vertex 6 5 0`n vertex 5 6 0`n endloop`nendsolid replacement`n", [Text.Encoding]::ASCII)
	[IO.File]::WriteAllText($prefixStl, "outer looper`nvertex 0 0 0`nvertex 1 0 0`nvertex 0 1 0`nendloop`n", [Text.Encoding]::ASCII)
	[IO.File]::WriteAllText($largeCoordinateStl, "outer loop`nvertex -9e12 0 0`nvertex 0 1 0`nvertex 9e12 0 0`nendloop`n", [Text.Encoding]::ASCII)
	[IO.File]::WriteAllText($neighborStl, "outer loop`nvertex 0 0 0`nvertex 1 0 0`nvertex 0 1 0`nendloop`nouter loop`nvertex 0 0 0`nvertex 1.000001 0 0`nvertex 0 1 0`nendloop`n", [Text.Encoding]::ASCII)
	[IO.File]::WriteAllText($overfullStl, "outer loop`nvertex 0 0 0`nvertex 1 0 0`nvertex 0 1 0`nvertex 0 0 1`nendloop`n", [Text.Encoding]::ASCII)
	[IO.File]::WriteAllText($largeSpacingStl, "outer loop`nvertex 9e12 9e12 9e12`nvertex 9000000000001 9e12 9e12`nvertex 9e12 9000000000001 9e12`nendloop`n", [Text.Encoding]::ASCII)
	[IO.File]::WriteAllText($extraWhitespaceStl, "outer loop`nvertex 0 0 0`nvertex 1  0 0`nvertex 0 1 0`nendloop`n", [Text.Encoding]::ASCII)
	[IO.File]::WriteAllText($negativeStl, "outer loop`nvertex -2 -3 -4`nvertex -1 -3 -4`nvertex -2 -2 -4`nendloop`n", [Text.Encoding]::ASCII)

	$query = "{{0,0,0}{1,0,0}{0,1,0}}"
	$hit = Invoke-Cli $consoleExecutable @($validStl, $query)
	Assert-CliResult $hit ([int]0) "Given triangle found." "Console hit invocation"
	$specialCharacterStl = Join-Path $tempDirectory "triangle & (special) fixture.stl"
	[IO.File]::WriteAllText($specialCharacterStl, $stlContents, [Text.Encoding]::ASCII)
	$specialCharacterPathHit = Invoke-Cli $consoleExecutable @($specialCharacterStl, $query)
	Assert-CliResult $specialCharacterPathHit ([int]0) "Given triangle found." "Console special-character path argument"
	$relativeFixtureHit = Invoke-Cli $consoleExecutable @(
		".\GeometricHashTable.Console\disk_solid_32.stl",
		"{{-0.192147196,-8.049096780,1}{-10,-10,1}{0,-10,1}}")
	Assert-CliResult $relativeFixtureHit ([int]0) "Given triangle found." "Console relative fixture path"
	$formattedQuery = "  { { +0.0 , -0.0 , 0e0 } { 1e0 , 0.000 , -0 } { 0 , 1.0e+0 , 0 } }  "
	$formattedHit = Invoke-Cli $consoleExecutable @($validStl, $formattedQuery)
	Assert-CliResult $formattedHit ([int]0) "Given triangle found." "Console whitespace and scientific query"
	$duplicateHit = Invoke-Cli $consoleExecutable @($duplicateStl, $query)
	Assert-CliResult $duplicateHit ([int]0) "Given triangle found." "Console duplicate facet invocation"
	$tiedVertexStl = Join-Path $tempDirectory "quantized vertex ties.stl"
	[IO.File]::WriteAllText($tiedVertexStl, "outer loop`nvertex 1 2 3`nvertex 1.0000004 2 3`nvertex 4 5 6`nendloop`n", [Text.Encoding]::ASCII)
	Assert-CliResult (Invoke-Cli $consoleExecutable @($tiedVertexStl, "{{4,5,6}{1.0000004,2,3}{1,2,3}}")) ([int]0) "Given triangle found." "Console tied-vertex permutation"
	Assert-CliResult (Invoke-Cli $consoleExecutable @($tiedVertexStl, "{{4,5,6}{1.0000006,2,3}{1,2,3}}")) ([int]0) "Given triangle not found." "Console tied-vertex adjacent-cell miss"
	$extraWhitespace = Invoke-Cli $consoleExecutable @($extraWhitespaceStl, $query)
	Assert-CliFailure $extraWhitespace "Exception:" "Console multi-character STL separator"
	# Characterize the current prefix match; this is not valid STL syntax.
	$prefixHit = Invoke-Cli $consoleExecutable @($prefixStl, $query)
	Assert-CliResult $prefixHit ([int]0) "Given triangle found." "Console outer-loop prefix invocation"
	$largeHit = Invoke-Cli $consoleExecutable @($largeCoordinateStl, "{{9e12,0,0}{-9e12,0,0}{0,1,0}}")
	Assert-CliResult $largeHit ([int]0) "Given triangle found." "Console large-coordinate hit"
	$largeMiss = Invoke-Cli $consoleExecutable @($largeCoordinateStl, "{{9e12,0,0}{-8999999999999,0,0}{0,1,0}}")
	Assert-CliResult $largeMiss ([int]0) "Given triangle not found." "Console large-coordinate miss"

	$miss = Invoke-Cli $consoleExecutable @($validStl, "{{5,5,5}{6,5,5}{5,6,5}}")
	Assert-CliResult $miss ([int]0) "Given triangle not found." "Console miss invocation"

	$mutableStl = Join-Path $tempDirectory "replaced fixture.stl"
	[IO.File]::WriteAllText($mutableStl, $stlContents, [Text.Encoding]::ASCII)
	Assert-CliResult (Invoke-Cli $consoleExecutable @($mutableStl, $query)) ([int]0) "Given triangle found." "Console original fixture"
	[IO.File]::WriteAllText($mutableStl, $malformedContents, [Text.Encoding]::ASCII)
	Assert-CliFailure (Invoke-Cli $consoleExecutable @($mutableStl, $query)) "Exception:" "Console replaced malformed fixture"
	[IO.File]::WriteAllText($mutableStl, [IO.File]::ReadAllText($replacementStl), [Text.Encoding]::ASCII)
	Assert-CliResult (Invoke-Cli $consoleExecutable @($mutableStl, $query)) ([int]0) "Given triangle not found." "Console replaced fixture no longer contains original"
	Assert-CliResult (Invoke-Cli $consoleExecutable @($mutableStl, "{{5,5,0}{6,5,0}{5,6,0}}")) ([int]0) "Given triangle found." "Console replaced fixture contains replacement"

	$eofFacet = Invoke-Cli $consoleExecutable @($eofStl, $query)
	Assert-CliResult $eofFacet ([int]0) "Given triangle found." "Console complete facet at EOF"
	$emptyFile = Invoke-Cli $consoleExecutable @($emptyStl, "{{0,0,0}{0,0,0}{0,0,0}}")
	Assert-CliResult $emptyFile ([int]0) "Given triangle not found." "Console empty file"
	$whitespaceQuery = Invoke-Cli $consoleExecutable @($emptyStl, " `t ")
	Assert-CliFailure $whitespaceQuery "Exception: Invalid triangle input." "Console whitespace-only query"
	if ($whitespaceQuery.StandardError.TrimEnd([char[]]@("`r", "`n")) -ne "Exception: Invalid triangle input.") {
		throw "Console whitespace-only query produced an unexpected diagnostic: $($whitespaceQuery.StandardError)"
	}

	$invalidArguments = Invoke-Cli $consoleExecutable @()
	Assert-CliFailure $invalidArguments "Usage:" "Console argument validation"
	$missingQuery = Invoke-Cli $consoleExecutable @($validStl)
	Assert-CliFailure $missingQuery "Usage:" "Console missing query"
	$extraArgument = Invoke-Cli $consoleExecutable @($validStl, $query, "extra")
	Assert-CliFailure $extraArgument "Usage:" "Console extra argument"
	$emptyPath = Invoke-Cli $consoleExecutable @("", $query)
	Assert-CliFailure $emptyPath "Usage:" "Console empty file path"
	$emptyQuery = Invoke-Cli $consoleExecutable @($validStl, "")
	Assert-CliFailure $emptyQuery "Usage:" "Console empty query"
	$missingFile = Invoke-Cli $consoleExecutable @((Join-Path $tempDirectory "missing.stl"), $query)
	Assert-CliFailure $missingFile "Usage:" "Console missing file"
	$missingFileAndInvalidQuery = Invoke-Cli $consoleExecutable @((Join-Path $tempDirectory "missing.stl"), "invalid")
	Assert-CliFailure $missingFileAndInvalidQuery "Usage:" "Console missing file takes precedence over query parsing"
	if ($missingFileAndInvalidQuery.StandardError -ne $missingFile.StandardError) {
		throw "Console missing-file usage changed with an invalid query: $($missingFileAndInvalidQuery.StandardError)"
	}

	$lockedFile = [IO.File]::Open($validStl, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::None)
	try {
		$lockedResult = Invoke-Cli $consoleExecutable @($validStl, $query)
		if ($lockedResult.ExitCode -ne 1 -or $lockedResult.StandardError.TrimEnd([char[]]@("`r", "`n")) -ne "Failed to build Hash table." -or
			-not [string]::IsNullOrEmpty($lockedResult.StandardOutput)) {
			throw "Console locked-file handling failed (exit $($lockedResult.ExitCode)); stdout: $($lockedResult.StandardOutput); stderr: $($lockedResult.StandardError)"
		}
	}
	finally {
		$lockedFile.Dispose()
	}

	$unlockedResult = Invoke-Cli $consoleExecutable @($validStl, $query)
	Assert-CliResult $unlockedResult ([int]0) "Given triangle found." "Console recovery after file unlock"

	$permutations = @(
		"{{0,0,0}{1,0,0}{0,1,0}}",
		"{{0,0,0}{0,1,0}{1,0,0}}",
		"{{1,0,0}{0,0,0}{0,1,0}}",
		"{{1,0,0}{0,1,0}{0,0,0}}",
		"{{0,1,0}{0,0,0}{1,0,0}}",
		"{{0,1,0}{1,0,0}{0,0,0}}"
	)
	foreach ($permutation in $permutations) {
		$reordered = Invoke-Cli $consoleExecutable @($validStl, $permutation)
		Assert-CliResult $reordered ([int]0) "Given triangle found." "Console query permutation $permutation"
	}

	$fixtureCases = @(
		@{ File = "wavy_surface_100000.stl"; Hit = "{{1,1,0.6646931}{0,0,0}{1,0,0.6661729}}"; Miss = "{{1,1,0.6646931}{0,0,0}{1,0,0.6661749}}" },
		@{ File = "disk_solid_32.stl"; Hit = "{{-0.192147196,-8.049096780,1}{-10,-10,1}{0,-10,1}}"; Miss = "{{-0.192147196,-8.049096780,2}{-10,-10,2}{0,-10,2}}" }
	)
	foreach ($fixture in $fixtureCases) {
		$fixturePath = Join-Path $PSScriptRoot "GeometricHashTable.Console\$($fixture.File)"
		$fixtureHit = Invoke-Cli $consoleExecutable @($fixturePath, $fixture.Hit)
		Assert-CliResult $fixtureHit ([int]0) "Given triangle found." "Console $($fixture.File) hit"
		$fixtureMiss = Invoke-Cli $consoleExecutable @($fixturePath, $fixture.Miss)
		Assert-CliResult $fixtureMiss ([int]0) "Given triangle not found." "Console $($fixture.File) miss"
	}

	$wavyFixturePath = Join-Path $PSScriptRoot "GeometricHashTable.Console\wavy_surface_100000.stl"
	$wavyQueryPermutations = @(
		"{{1,1,0.6646931}{0,0,0}{1,0,0.6661729}}",
		"{{1,1,0.6646931}{1,0,0.6661729}{0,0,0}}",
		"{{0,0,0}{1,1,0.6646931}{1,0,0.6661729}}",
		"{{0,0,0}{1,0,0.6661729}{1,1,0.6646931}}",
		"{{1,0,0.6661729}{1,1,0.6646931}{0,0,0}}",
		"{{1,0,0.6661729}{0,0,0}{1,1,0.6646931}}"
	)
	foreach ($permutation in $wavyQueryPermutations) {
		$permutedHit = Invoke-Cli $consoleExecutable @($wavyFixturePath, $permutation)
		Assert-CliResult $permutedHit ([int]0) "Given triangle found." "Console wavy fixture query permutation $permutation"
	}

	$diskFixturePath = Join-Path $PSScriptRoot "GeometricHashTable.Console\disk_solid_32.stl"
	$diskQueryPermutations = @(
		"{{-0.192147196,-8.049096780,1}{-10,-10,1}{0,-10,1}}",
		"{{-0.192147196,-8.049096780,1}{0,-10,1}{-10,-10,1}}",
		"{{-10,-10,1}{-0.192147196,-8.049096780,1}{0,-10,1}}",
		"{{-10,-10,1}{0,-10,1}{-0.192147196,-8.049096780,1}}",
		"{{0,-10,1}{-0.192147196,-8.049096780,1}{-10,-10,1}}",
		"{{0,-10,1}{-10,-10,1}{-0.192147196,-8.049096780,1}}"
	)
	foreach ($permutation in $diskQueryPermutations) {
		$permutedHit = Invoke-Cli $consoleExecutable @($diskFixturePath, $permutation)
		Assert-CliResult $permutedHit ([int]0) "Given triangle found." "Console disk fixture query permutation $permutation"
	}

	$sameCell = Invoke-Cli $consoleExecutable @($validStl, "{{0.0000004,0,0}{1,0,0}{0,1,0}}")
	Assert-CliResult $sameCell ([int]0) "Given triangle found." "Console same-cell query"
	$adjacentCell = Invoke-Cli $consoleExecutable @($validStl, "{{0.0000006,0,0}{1,0,0}{0,1,0}}")
	Assert-CliResult $adjacentCell ([int]0) "Given triangle not found." "Console adjacent-cell query"
	$coordinateValues = @("0", "0", "0", "1", "0", "0", "0", "1", "0")
	foreach ($coordinateIndex in 0..8) {
		foreach ($delta in @(-0.0000004, 0.0000004, -0.0000006, 0.0000006)) {
			$candidateCoordinates = @($coordinateValues)
			$coordinate = [double]::Parse($coordinateValues[$coordinateIndex], [Globalization.CultureInfo]::InvariantCulture)
			$candidateCoordinates[$coordinateIndex] = [string]::Format(
				[Globalization.CultureInfo]::InvariantCulture, "{0:R}", $coordinate + $delta)
			$coordinateQuery = "{{" + ($candidateCoordinates[0..2] -join ",") + "}{" +
				($candidateCoordinates[3..5] -join ",") + "}{" +
				($candidateCoordinates[6..8] -join ",") + "}}"
			$result = Invoke-Cli $consoleExecutable @($validStl, $coordinateQuery)
			$expectedText = if ([math]::Abs($delta) -lt 0.0000005) {
				"Given triangle found."
			}
			else {
				"Given triangle not found."
			}
			Assert-CliResult $result ([int]0) $expectedText `
				"Console quantization delta $delta at coordinate $coordinateIndex"
		}
	}
	foreach ($coordinate in @("0.0000005", "-0.0000005")) {
		$boundary = Invoke-Cli $consoleExecutable @($validStl, "{{$coordinate,0,0}{1,0,0}{0,1,0}}")
		Assert-CliResult $boundary ([int]0) "Given triangle not found." "Console exact half-cell query $coordinate"
	}

	$negativeCoordinates = @("-2", "-3", "-4", "-1", "-3", "-4", "-2", "-2", "-4")
	foreach ($coordinateIndex in 0..8) {
		foreach ($delta in @(-0.0000004, 0.0000004, -0.0000006, 0.0000006)) {
			$candidateCoordinates = @($negativeCoordinates)
			$coordinate = [double]::Parse($negativeCoordinates[$coordinateIndex], [Globalization.CultureInfo]::InvariantCulture)
			$candidateCoordinates[$coordinateIndex] = [string]::Format(
				[Globalization.CultureInfo]::InvariantCulture, "{0:R}", $coordinate + $delta)
			$coordinateQuery = "{{" + ($candidateCoordinates[0..2] -join ",") + "}{" +
				($candidateCoordinates[3..5] -join ",") + "}{" +
				($candidateCoordinates[6..8] -join ",") + "}}"
			$result = Invoke-Cli $consoleExecutable @($negativeStl, $coordinateQuery)
			$expectedText = if ([math]::Abs($delta) -lt 0.0000005) {
				"Given triangle found."
			}
			else {
				"Given triangle not found."
			}
			Assert-CliResult $result ([int]0) $expectedText `
				"Console negative-coordinate quantization delta $delta at coordinate $coordinateIndex"
		}
	}

	# Current parser behavior, not a syntax-validity guarantee.
	$missingClosingDelimiters = Invoke-Cli $consoleExecutable @($validStl, "{{0,0,0}{1,0,0}{0,1,0")
	Assert-CliResult $missingClosingDelimiters ([int]0) "Given triangle found." "Console missing closing delimiters"
	$arbitraryDelimiters = Invoke-Cli $consoleExecutable @($validStl, "[<0;0;0>(1|0|0)[0:1:0]")
	Assert-CliResult $arbitraryDelimiters ([int]0) "Given triangle found." "Console arbitrary delimiters"
	$trailingQueryText = Invoke-Cli $consoleExecutable @($validStl, "{{0,0,0}{1,0,0}{0,1,0}} ignored")
	Assert-CliResult $trailingQueryText ([int]0) "Given triangle found." "Console ignored trailing query text"

	$malformedInput = Invoke-Cli $consoleExecutable @($malformedStl, $query)
	Assert-CliFailure $malformedInput "Exception:" "Console malformed STL handling"
	$partialMalformedInput = Invoke-Cli $consoleExecutable @($partialMalformedStl, $query)
	Assert-CliFailure $partialMalformedInput "Exception:" "Console malformed STL after a valid facet"
	if ($partialMalformedInput.StandardOutput.Contains("Given triangle")) {
		throw "Console reported a lookup after a later facet failed: $($partialMalformedInput.StandardOutput)"
	}
	$malformedAndInvalidQuery = Invoke-Cli $consoleExecutable @($malformedStl, "invalid")
	Assert-CliFailure $malformedAndInvalidQuery "Exception:" "Console malformed STL takes precedence over query parsing"
	if ($malformedAndInvalidQuery.StandardError -ne $malformedInput.StandardError) {
		throw "Console malformed-STL diagnostic changed with an invalid query: $($malformedAndInvalidQuery.StandardError)"
	}

	$invalidPositionStl = Join-Path $tempDirectory "invalid-coordinate.stl"
	$stlCoordinates = @("0", "0", "0", "1", "0", "0", "0", "1", "0")
	for ($index = 0; $index -lt $stlCoordinates.Count; $index++) {
		foreach ($replacement in @("invalid", "1e9999")) {
			$coordinates = @($stlCoordinates)
			$coordinates[$index] = $replacement
			$contents = "outer loop`nvertex " + ($coordinates[0..2] -join " ") +
				"`nvertex " + ($coordinates[3..5] -join " ") +
				"`nvertex " + ($coordinates[6..8] -join " ") + "`nendloop`n"
			[IO.File]::WriteAllText($invalidPositionStl, $contents, [Text.Encoding]::ASCII)
			$result = Invoke-Cli $consoleExecutable @($invalidPositionStl, $query)
			Assert-CliFailure $result "Exception:" "Console STL coordinate $index ($replacement)"
			if ($result.StandardOutput.Contains("Given triangle")) {
				throw "Console reported a lookup after STL coordinate $index failed: $($result.StandardOutput)"
			}
		}
	}

	foreach ($invalidQuery in @("{{-,0,0}{1,0,0}{0,1,0}}", "{{1e999,0,0}{1,0,0}{0,1,0}}", "{{0,0,0}{1,0,0}")) {
		$invalidInput = Invoke-Cli $consoleExecutable @($validStl, $invalidQuery)
		Assert-CliFailure $invalidInput "Exception: Invalid triangle input." "Console invalid query handling"
	}

	$directoryInput = Invoke-Cli $consoleExecutable @($tempDirectory, $query)
	Assert-CliFailure $directoryInput "Usage:" "Console directory input"

	$baseCoordinates = @("0", "0", "0", "1", "0", "0", "0", "1", "0")
	for ($index = 0; $index -lt $baseCoordinates.Count; $index++) {
		foreach ($replacement in @("bad", "1e9999", "3")) {
			$coordinates = @($baseCoordinates)
			$coordinates[$index] = $replacement
			$modifiedQuery = "{{" + ($coordinates[0..2] -join ",") + "}{" +
				($coordinates[3..5] -join ",") + "}{" + ($coordinates[6..8] -join ",") + "}}"
			$result = Invoke-Cli $consoleExecutable @($validStl, $modifiedQuery)
			if ($replacement -in @("bad", "1e9999")) {
				Assert-CliFailure $result "Exception: Invalid triangle input." "Console invalid or out-of-range coordinate $index ($replacement)"
			}
			else {
				Assert-CliResult $result ([int]0) "Given triangle not found." "Console changed coordinate $index"
			}
		}
	}

	$benchmarkHelp = Invoke-Cli $benchmarkExecutable @("--help")
	Assert-CliResult $benchmarkHelp ([int]0) "[construction-runs] [lookup-iterations]" "Benchmark help"
	$shortBenchmarkHelp = Invoke-Cli $benchmarkExecutable @("-h")
	Assert-CliResult $shortBenchmarkHelp ([int]0) "[construction-runs] [lookup-iterations]" "Benchmark short help"
	$helpOverridesInvalidOptions = Invoke-Cli $benchmarkExecutable @("--help", "missing.stl", "not-a-number", "extra")
	Assert-CliResult $helpOverridesInvalidOptions ([int]0) "[construction-runs] [lookup-iterations]" "Benchmark help takes precedence over trailing arguments"

	$missingBenchmarkFixture = Join-Path $tempDirectory "missing.stl"
	$missingBenchmarkInput = Invoke-Cli $benchmarkExecutable @($missingBenchmarkFixture, "1", "1")
	Assert-CliResult $missingBenchmarkInput ([int]1) "STL fixture not found:" "Benchmark missing fixture handling" "stderr"
	if ($missingBenchmarkInput.Output.Contains("Construction (")) {
		throw "Benchmark missing fixture handling reported construction results: $($missingBenchmarkInput.Output)"
	}

	$zeroIterationBenchmark = Invoke-Cli $benchmarkExecutable @($validStl, "0", "0")
	Assert-CliResult $zeroIterationBenchmark ([int]0) "Construction runs: 1" "Benchmark zero-iteration fallback"
	if ($zeroIterationBenchmark.StandardOutput -notmatch '(?m)^Lookup iterations: 1\r?$') {
		throw "Benchmark did not report the effective lookup iteration fallback: $($zeroIterationBenchmark.StandardOutput)"
	}
	if (-not $zeroIterationBenchmark.Output.Contains("facets=1 occupied-slots=1 found=1 hit-rate=100.00%")) {
		throw "Benchmark correctness validation did not report the expected single-facet result: $($zeroIterationBenchmark.Output)"
	}
	$expectedBenchmarkSections = @(
		"Benchmark summary statistics validation: passed",
		"Hypothetical byte-slot initialization strategies (",
		"unbuilt-table-lookup-and-recovery: passed",
		"build-api-failure-and-recovery: passed",
		"partial-malformed-rebuild-and-recovery: passed",
		"whitespace-rebuild-and-recovery: passed",
		"construct-reuse-missing-file-1m: false (existing contents cleared)",
		"lookup-one-bucket-mixed-order",
		"Raw and normalized permutation lookup validation",
		"lookup-permutations-raw-normalized",
		"Quantized vertex ties and adjacent-cell lookup validation",
		"lookup-quantized-tie-permutations",
		"Construction (",
		"construct-grow-250k-to-1m",
		"construct-shrink-1m-to-250k",
		"Lookup (",
		"Valid multi-facet STL correctness preflight",
		"lookup-valid-multi-facet-hit-miss",
		"Negative scientific-notation lookup validation",
		"Known-defect characterization: interleaved record creates a partial-facet hit",
		"Incomplete-facet recovery validation",
		"Known-defect characterization: incomplete facet creates a phantom hit",
		"Missing-endloop validation",
		"Known-defect characterization: missing endloop swallows following facet",
		"Known-defect characterization: empty facet creates an origin hit",
		"Repeated-vertex triangle lookup validation",
		"Direct-map collision lookup validation",
		"Hash microbenchmark",
		"Triangle hash distribution",
		"Hash distribution",
		"Tolerance and normalization microbenchmarks",
		"Triangle equality workload",
		"In-place normalization workload",
		"Consecutive parser workloads",
		"Facet block parser workload",
		"Synthetic STL construction",
		"Synthetic direct-map collision workload",
		"Fixture parser/oracle validation",
		"Randomized direct-map slot-state workloads",
		"lookup-random-retained-hit",
		"lookup-random-empty-slot-miss",
		"lookup-random-occupied-slot-miss",
		"lookup-random-mixed-slot-states",
		"Hash-table capacity scaling lookup workload (2048 stored facets)",
		"Duplicate and degenerate facet workload (768 emitted facets)"
	)
	foreach ($section in $expectedBenchmarkSections) {
		if (-not $zeroIterationBenchmark.Output.Contains($section)) {
			throw "Benchmark smoke run did not reach '$section': $($zeroIterationBenchmark.Output)"
		}
	}
	foreach ($capacity in @(64, 256, 4096, 65536, 250000, 1000000)) {
		$pattern = '(?m)^construct-lookup-capacity-' + $capacity + '\s+occupied=(?<occupied>\d+)/' + $capacity +
			' build=\d+\.\d{3} ms lookup=\d+\.\d{3} ns/op throughput=(?:n/a|\d+\.\d{2}) ops/sec checksum=1\r?$'
		$row = [regex]::Match($zeroIterationBenchmark.StandardOutput, $pattern)
		if (-not $row.Success -or [int]$row.Groups['occupied'].Value -lt 1 -or
			[int]$row.Groups['occupied'].Value -gt [math]::Min($capacity, 2048)) {
			throw "Benchmark capacity $capacity produced an invalid result: $($zeroIterationBenchmark.StandardOutput)"
		}
	}
	Assert-BenchmarkMeasurement $zeroIterationBenchmark "construct-duplicate-degenerate" "summary" "Benchmark duplicate construction timing"
	if ($zeroIterationBenchmark.StandardOutput -notmatch '(?m)^lookup-duplicate-degenerate\s+time=\d+\.\d{3} ns/op throughput=(?:n/a|\d+\.\d{2}) ops/sec checksum=1\r?$') {
		throw "Benchmark duplicate workload did not validate its lookup: $($zeroIterationBenchmark.StandardOutput)"
	}
	if ($zeroIterationBenchmark.StandardOutput -notmatch '(?m)^lookup-quantized-tie-permutations\s+queries=12 hits=[01]/1 time=\d+\.\d{3} ns/op throughput=(?:n/a|\d+\.\d{2}) ops/sec\r?$') {
		throw "Benchmark tied-vertex workload produced an invalid result: $($zeroIterationBenchmark.StandardOutput)"
	}
	Assert-BenchmarkMeasurement $zeroIterationBenchmark "construct-table-1m" "summary" "Benchmark construction timing"
	Assert-BenchmarkMeasurement $zeroIterationBenchmark "init-slots-serial" "summary" "Benchmark serial initialization timing"
	Assert-BenchmarkMeasurement $zeroIterationBenchmark "init-slots-parallel" "summary" "Benchmark parallel initialization timing"
	Assert-BenchmarkMeasurement $zeroIterationBenchmark "init-slots-bulk-zero" "summary" "Benchmark bulk initialization timing"
	Assert-BenchmarkMeasurement $zeroIterationBenchmark "lookup-known" "lookup" "Benchmark lookup timing"
	Assert-BenchmarkTimingRows $zeroIterationBenchmark "Benchmark smoke timing output"
	if ($zeroIterationBenchmark.StandardOutput -notmatch '(?m)^lookup-console-normalize-and-lookup\s+time=\d+\.\d{3} ns/op throughput=(?:n/a|\d+\.\d{2}) ops/sec checksum=1\r?$') {
		throw "Benchmark did not validate the console-style normalized lookup: $($zeroIterationBenchmark.StandardOutput)"
	}

	$shippedBenchmarkFixtures = @(
		@{ File = "wavy_surface_100000.stl"; Facets = 100000 },
		@{ File = "disk_solid_32.stl"; Facets = 128 }
	)
	foreach ($fixture in $shippedBenchmarkFixtures) {
		$fixturePath = Join-Path $PSScriptRoot "GeometricHashTable.Console\$($fixture.File)"
		$result = Invoke-Cli $benchmarkExecutable @($fixturePath, "1", "32")
		Assert-CliResult $result ([int]0) "Fixture parser/oracle validation" "Benchmark $($fixture.File)"
		$validation = [regex]::Match($result.StandardOutput,
			'(?m)^  facets=(\d+) occupied-slots=(\d+) found=(\d+) hit-rate=\d+\.\d{2}%\r?$')
		if (-not $validation.Success -or [int]$validation.Groups[1].Value -ne $fixture.Facets -or
			$validation.Groups[2].Value -ne $validation.Groups[3].Value) {
			throw "Benchmark $($fixture.File) did not validate the expected facet count and oracle hits: $($result.StandardOutput)"
		}
		if ($result.StandardOutput -notmatch '(?m)^lookup-console-normalize-and-lookup\s+time=\d+\.\d{3} ns/op throughput=(?:n/a|\d+\.\d{2}) ops/sec checksum=32\r?$') {
			throw "Benchmark $($fixture.File) did not validate all normalized permutations: $($result.StandardOutput)"
		}
		if ($result.StandardOutput -notmatch '(?m)^lookup-duplicate-degenerate\s+time=\d+\.\d{3} ns/op throughput=(?:n/a|\d+\.\d{2}) ops/sec checksum=16\r?$') {
			throw "Benchmark $($fixture.File) produced the wrong duplicate workload checksum: $($result.StandardOutput)"
		}
	}
	$relativeBenchmark = Invoke-Cli $benchmarkExecutable @(
		".\GeometricHashTable.Console\disk_solid_32.stl", "1", "1")
	Assert-CliResult $relativeBenchmark ([int]0) `
		"facets=128 occupied-slots=128 found=128 hit-rate=100.00%" "Benchmark relative fixture path"

	$duplicateBenchmark = Invoke-Cli $benchmarkExecutable @($duplicateStl, "1", "1")
	Assert-CliResult $duplicateBenchmark ([int]0) "facets=2 occupied-slots=1 found=2 hit-rate=100.00%" "Benchmark duplicate facets"
	$negativeBenchmark = Invoke-Cli $benchmarkExecutable @($negativeStl, "1", "5")
	Assert-CliResult $negativeBenchmark ([int]0) "facets=1 occupied-slots=1 found=1 hit-rate=100.00%" "Benchmark negative-coordinate fixture"
	if ($negativeBenchmark.StandardOutput -notmatch '(?m)^lookup-console-normalize-and-lookup\s+time=\d+\.\d{3} ns/op throughput=(?:n/a|\d+\.\d{2}) ops/sec checksum=5\r?$') {
		throw "Benchmark negative-coordinate fixture did not validate all requested lookups: $($negativeBenchmark.StandardOutput)"
	}
	$replacementBenchmark = Invoke-Cli $benchmarkExecutable @($replacementStl, "1", "1")
	Assert-CliResult $replacementBenchmark ([int]0) "facets=1 occupied-slots=1 found=1 hit-rate=100.00%" "Benchmark fixture matching original replacement triangle"
	$neighborBenchmark = Invoke-Cli $benchmarkExecutable @($neighborStl, "1", "7")
	Assert-CliResult $neighborBenchmark ([int]0) "facets=2 occupied-slots=2 found=2 hit-rate=100.00%" "Benchmark neighboring triangles"
	if ($neighborBenchmark.StandardOutput -notmatch '(?m)^Lookup iterations: 7\r?$') {
		throw "Benchmark did not report the requested lookup iterations: $($neighborBenchmark.StandardOutput)"
	}
	if ($neighborBenchmark.StandardOutput -notmatch '(?m)^lookup-adjacent-quantized-cell-miss\s+time=') {
		throw "Benchmark did not measure an absent adjacent-cell query: $($neighborBenchmark.StandardOutput)"
	}
	$multiFacetStl = Join-Path $tempDirectory "generated multi-facet.stl"
	$multiFacetContents = "solid generated`n"
	for ($index = 0; $index -lt 8; $index++) {
		$x = 10 * $index
		$multiFacetContents += "  facet normal 0 0 1`n    outer loop`n      vertex $x 0 0`n      vertex $($x + 1) 0 0`n      vertex $x 1 0`n    endloop`n  endfacet`n"
	}
	$multiFacetContents += "endsolid generated`n"
	[IO.File]::WriteAllText($multiFacetStl, $multiFacetContents, [Text.Encoding]::ASCII)
	$multiFacetBenchmark = Invoke-Cli $benchmarkExecutable @($multiFacetStl, "1", "11")
	Assert-CliResult $multiFacetBenchmark ([int]0) "Fixture parser/oracle validation" "Benchmark generated multi-facet fixture"
	$multiFacetValidation = [regex]::Match($multiFacetBenchmark.StandardOutput,
		'(?m)^  facets=8 occupied-slots=(\d+) found=\1 hit-rate=\d+\.\d{2}%\r?$')
	if (-not $multiFacetValidation.Success -or [int]$multiFacetValidation.Groups[1].Value -lt 1 -or
		[int]$multiFacetValidation.Groups[1].Value -gt 8) {
		throw "Benchmark generated multi-facet fixture did not match its oracle: $($multiFacetBenchmark.StandardOutput)"
	}
	if ($multiFacetBenchmark.StandardOutput -notmatch '(?m)^lookup-console-normalize-and-lookup\s+time=\d+\.\d{3} ns/op throughput=(?:n/a|\d+\.\d{2}) ops/sec checksum=11\r?$') {
		throw "Benchmark generated multi-facet fixture did not validate all requested lookup iterations: $($multiFacetBenchmark.StandardOutput)"
	}
	$zeroPaddedBenchmarkOptions = Invoke-Cli $benchmarkExecutable @($validStl, "0002", "0003")
	Assert-CliResult $zeroPaddedBenchmarkOptions ([int]0) "Construction runs: 2" "Benchmark zero-padded numeric options"
	if ($zeroPaddedBenchmarkOptions.StandardOutput -notmatch '(?m)^Lookup iterations: 3\r?$') {
		throw "Benchmark did not parse zero-padded lookup iterations: $($zeroPaddedBenchmarkOptions.StandardOutput)"
	}
	Assert-BenchmarkMeasurement $zeroPaddedBenchmarkOptions "construct-table-1m" "summary" "Benchmark repeated construction timing"
	Assert-BenchmarkMeasurement $zeroPaddedBenchmarkOptions "lookup-known" "lookup" "Benchmark multi-iteration lookup timing"
	if ($zeroPaddedBenchmarkOptions.StandardOutput -notmatch '(?m)^lookup-console-normalize-and-lookup\s+time=\d+\.\d{3} ns/op throughput=(?:n/a|\d+\.\d{2}) ops/sec checksum=3\r?$') {
		throw "Benchmark did not validate all requested lookup iterations: $($zeroPaddedBenchmarkOptions.StandardOutput)"
	}
	if ($zeroPaddedBenchmarkOptions.StandardOutput -notmatch '(?m)^lookup-duplicate-degenerate\s+time=\d+\.\d{3} ns/op throughput=(?:n/a|\d+\.\d{2}) ops/sec checksum=2\r?$') {
		throw "Benchmark duplicate/degenerate lookup remainder checksum was incorrect: $($zeroPaddedBenchmarkOptions.StandardOutput)"
	}
	$largeSpacingBenchmark = Invoke-Cli $benchmarkExecutable @($largeSpacingStl, "1", "1")
	Assert-CliResult $largeSpacingBenchmark ([int]0) "lookup-same-quantized-cell-hit: skipped (no representable perturbation)" "Benchmark unrepresentable same-cell perturbation"
	Assert-CliResult $largeSpacingBenchmark ([int]0) "lookup-adjacent-quantized-cell-miss: skipped (no absent neighboring query)" "Benchmark unrepresentable adjacent-cell perturbation"

	foreach ($invalidFixture in @($malformedStl, $overfullStl)) {
		$invalidBenchmarkFixture = Invoke-Cli $benchmarkExecutable @($invalidFixture, "1", "1")
		Assert-CliResult $invalidBenchmarkFixture ([int]1) "Benchmark failed: Invalid fixture record" "Benchmark malformed fixture $invalidFixture" "stderr"
		if ($invalidBenchmarkFixture.StandardOutput.Contains("Construction (")) {
			throw "Benchmark processed a malformed fixture before rejecting it: $($invalidBenchmarkFixture.StandardOutput)"
		}
	}

	$unsafeFixture = Join-Path $tempDirectory "unsafe-quantization.stl"
	foreach ($vertex in @("1e100 0 0", "0 -1e100 0", "0 0 1e100")) {
		[IO.File]::WriteAllText($unsafeFixture, "outer loop`nvertex $vertex`nvertex 1 0 0`nvertex 0 1 0`nendloop`n", [Text.Encoding]::ASCII)
		$result = Invoke-Cli $benchmarkExecutable @($unsafeFixture, "1", "1")
		Assert-CliResult $result ([int]1) "Benchmark failed: Invalid fixture record" "Benchmark unsafe coordinate $vertex" "stderr"
		if ($result.StandardOutput.Contains("Construction (") -or $result.StandardOutput.Contains("Fixture parser/oracle validation")) {
			throw "Benchmark processed unsafe coordinate $vertex before rejecting it: $($result.StandardOutput)"
		}
	}
	$emptyBenchmark = Invoke-Cli $benchmarkExecutable @($emptyStl, "1", "1")
	Assert-CliResult $emptyBenchmark ([int]1) "Benchmark failed: Fixture must contain at least one facet" "Benchmark empty fixture" "stderr"
	if ($emptyBenchmark.StandardOutput.Contains("Construction (")) {
		throw "Benchmark processed an empty fixture before rejecting it: $($emptyBenchmark.StandardOutput)"
	}
	$metadataOnlyBenchmark = Invoke-Cli $benchmarkExecutable @($metadataOnlyStl, "1", "1")
	Assert-CliResult $metadataOnlyBenchmark ([int]1) "Benchmark failed: Fixture must contain at least one facet" `
		"Benchmark metadata-only fixture" "stderr"
	if ($metadataOnlyBenchmark.StandardOutput.Contains("Construction (") -or
		$metadataOnlyBenchmark.StandardOutput.Contains("Fixture parser/oracle validation")) {
		throw "Benchmark ran fixture workloads before rejecting a metadata-only fixture: $($metadataOnlyBenchmark.StandardOutput)"
	}
	$partialMalformedBenchmark = Invoke-Cli $benchmarkExecutable @($partialMalformedStl, "1", "1")
	Assert-CliResult $partialMalformedBenchmark ([int]1) "Benchmark failed: Invalid fixture record" `
		"Benchmark malformed fixture after a valid facet" "stderr"
	if ($partialMalformedBenchmark.StandardOutput.Contains("Construction (") -or
		$partialMalformedBenchmark.StandardOutput.Contains("Fixture parser/oracle validation")) {
		throw "Benchmark started workloads before rejecting a later malformed facet: $($partialMalformedBenchmark.StandardOutput)"
	}

	$invalidBenchmarkOption = Invoke-Cli $benchmarkExecutable @($validStl, "not-a-number", "1")
	Assert-CliFailure $invalidBenchmarkOption "Benchmark failed: Invalid benchmark construction-runs: not-a-number" "Benchmark invalid option handling"
	$emptyConstructionRuns = Invoke-Cli $benchmarkExecutable @($validStl, "", "1")
	Assert-CliFailure $emptyConstructionRuns "Benchmark failed: Invalid benchmark construction-runs." "Benchmark empty construction-runs option"
	$emptyLookupIterations = Invoke-Cli $benchmarkExecutable @($validStl, "1", "")
	Assert-CliFailure $emptyLookupIterations "Benchmark failed: Invalid benchmark lookup-iterations." "Benchmark empty lookup-iterations option"

	$overflowingConstructionRuns = Invoke-Cli $benchmarkExecutable @($validStl, "18446744073709551616", "1")
	Assert-CliFailure $overflowingConstructionRuns "Benchmark failed: Invalid benchmark construction-runs: 18446744073709551616" "Benchmark construction option overflow handling"

	$overflowingLookupIterations = Invoke-Cli $benchmarkExecutable @($validStl, "1", "18446744073709551616")
	Assert-CliFailure $overflowingLookupIterations "Benchmark failed: Invalid benchmark lookup-iterations: 18446744073709551616" "Benchmark lookup option overflow handling"

	foreach ($invalidOption in @("-1", "+1", "1x", "1.5", " 1")) {
		$invalidConstruction = Invoke-Cli $benchmarkExecutable @($validStl, $invalidOption, "1")
		Assert-CliFailure $invalidConstruction "Benchmark failed: Invalid benchmark construction-runs: $invalidOption" "Benchmark invalid construction option '$invalidOption'"
		$invalidLookup = Invoke-Cli $benchmarkExecutable @($validStl, "1", $invalidOption)
		Assert-CliFailure $invalidLookup "Benchmark failed: Invalid benchmark lookup-iterations: $invalidOption" "Benchmark invalid lookup option '$invalidOption'"
	}
	$extraBenchmarkArgument = Invoke-Cli $benchmarkExecutable @($validStl, "1", "1", "extra")
	Assert-CliFailure $extraBenchmarkArgument "Benchmark failed: Unexpected benchmark arguments." "Benchmark extra argument handling"
}
finally {
	Remove-Item -LiteralPath $tempDirectory -Recurse -Force
}

Write-Host "Console and benchmark CLI checks passed."
exit 0
