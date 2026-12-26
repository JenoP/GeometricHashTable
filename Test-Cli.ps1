$consoleExecutable = Join-Path $PSScriptRoot "x64\Release\GeometricHashTable.Console.exe"
$benchmarkExecutable = Join-Path $PSScriptRoot "x64\Release\GeometricHashTable.Benchmarks.exe"

foreach ($executable in @($consoleExecutable, $benchmarkExecutable)) {
	if (-not (Test-Path -LiteralPath $executable -PathType Leaf)) {
		throw "CLI test executable not found: $executable"
	}
}

function Invoke-Cli([string]$Executable, [string[]]$Arguments = @()) {
	$output = & $Executable @Arguments 2>&1
	$exitCode = $LASTEXITCODE
	return [pscustomobject]@{
		ExitCode = $exitCode
		Output = ($output | ForEach-Object { $_.ToString() }) -join [Environment]::NewLine
	}
}

function Assert-CliResult($Result, [int]$ExpectedExitCode, [string]$ExpectedText, [string]$Scenario) {
	if ($Result.ExitCode -ne $ExpectedExitCode -or -not $Result.Output.Contains($ExpectedText)) {
		throw "$Scenario failed (exit $($Result.ExitCode)): $($Result.Output)"
	}
}

$tempDirectory = Join-Path ([IO.Path]::GetTempPath()) "GeometricHashTable.CliTests.$([guid]::NewGuid().ToString('N'))"
New-Item -ItemType Directory -Path $tempDirectory | Out-Null

try {
	$validStl = Join-Path $tempDirectory "triangle fixture with spaces.stl"
	$malformedStl = Join-Path $tempDirectory "malformed.stl"
	$stlContents = "solid cli`n outer loop`n  vertex 0 0 0`n  vertex 1 0 0`n  vertex 0 1 0`n endloop`nendsolid cli`n"
	$malformedContents = "solid malformed`n outer loop`n  vertex invalid 0 0`n endloop`nendsolid malformed`n"
	[IO.File]::WriteAllText($validStl, $stlContents, [Text.Encoding]::ASCII)
	[IO.File]::WriteAllText($malformedStl, $malformedContents, [Text.Encoding]::ASCII)

	$query = "{{0,0,0}{1,0,0}{0,1,0}}"
	$hit = Invoke-Cli $consoleExecutable @($validStl, $query)
	Assert-CliResult $hit ([int]0) "Given triangle found." "Console hit invocation"

	$miss = Invoke-Cli $consoleExecutable @($validStl, "{{5,5,5}{6,5,5}{5,6,5}}")
	Assert-CliResult $miss ([int]0) "Given triangle not found." "Console miss invocation"

	$invalidArguments = Invoke-Cli $consoleExecutable @()
	Assert-CliResult $invalidArguments ([int]1) "Usage:" "Console argument validation"
	$missingQuery = Invoke-Cli $consoleExecutable @($validStl)
	Assert-CliResult $missingQuery ([int]1) "Usage:" "Console missing query"
	$extraArgument = Invoke-Cli $consoleExecutable @($validStl, $query, "extra")
	Assert-CliResult $extraArgument ([int]1) "Usage:" "Console extra argument"
	$missingFile = Invoke-Cli $consoleExecutable @((Join-Path $tempDirectory "missing.stl"), $query)
	Assert-CliResult $missingFile ([int]1) "Usage:" "Console missing file"

	$reordered = Invoke-Cli $consoleExecutable @($validStl, "{{1,0,0}{0,1,0}{0,0,0}}")
	Assert-CliResult $reordered ([int]0) "Given triangle found." "Console reordered query"
	if ($reordered.Output -notmatch '(?s)^Hash table build time: \d+ ms\.\s+Given triangle found\.\s+Triangle lookup time: \d+ ns\.$') {
		throw "Console report format was unexpected: $($reordered.Output)"
	}

	$malformedInput = Invoke-Cli $consoleExecutable @($malformedStl, $query)
	Assert-CliResult $malformedInput ([int]1) "Exception:" "Console malformed STL handling"

	foreach ($invalidQuery in @("{{-,0,0}{1,0,0}{0,1,0}}", "{{1e999,0,0}{1,0,0}{0,1,0}}", "{{0,0,0}{1,0,0}")) {
		$invalidInput = Invoke-Cli $consoleExecutable @($validStl, $invalidQuery)
		Assert-CliResult $invalidInput ([int]1) "Exception: Invalid triangle input." "Console invalid query handling"
		if ($invalidInput.Output.Contains("Triangle lookup time:")) {
			throw "Console invalid query produced a lookup report: $($invalidInput.Output)"
		}
	}

	$benchmarkHelp = Invoke-Cli $benchmarkExecutable @("--help")
	Assert-CliResult $benchmarkHelp ([int]0) "[construction-runs] [lookup-iterations]" "Benchmark help"

	$missingBenchmarkFixture = Join-Path $tempDirectory "missing.stl"
	$missingBenchmarkInput = Invoke-Cli $benchmarkExecutable @($missingBenchmarkFixture, "1", "1")
	Assert-CliResult $missingBenchmarkInput ([int]1) "STL fixture not found:" "Benchmark missing fixture handling"

	$zeroIterationBenchmark = Invoke-Cli $benchmarkExecutable @($validStl, "0", "0")
	Assert-CliResult $zeroIterationBenchmark ([int]0) "Construction runs: 1" "Benchmark zero-iteration fallback"
	if (-not $zeroIterationBenchmark.Output.Contains("facets=1 occupied-slots=1 found=1 hit-rate=100.00%")) {
		throw "Benchmark correctness validation did not report the expected single-facet result: $($zeroIterationBenchmark.Output)"
	}

	$invalidBenchmarkOption = Invoke-Cli $benchmarkExecutable @($validStl, "not-a-number", "1")
	Assert-CliResult $invalidBenchmarkOption ([int]1) "Benchmark failed:" "Benchmark invalid option handling"

	$overflowingConstructionRuns = Invoke-Cli $benchmarkExecutable @($validStl, "18446744073709551616", "1")
	Assert-CliResult $overflowingConstructionRuns ([int]1) "Benchmark failed:" "Benchmark construction option overflow handling"

	$overflowingLookupIterations = Invoke-Cli $benchmarkExecutable @($validStl, "1", "18446744073709551616")
	Assert-CliResult $overflowingLookupIterations ([int]1) "Benchmark failed:" "Benchmark lookup option overflow handling"

	foreach ($invalidOption in @("-1", "+1", "1x", "1.5", " 1")) {
		$invalidConstruction = Invoke-Cli $benchmarkExecutable @($validStl, $invalidOption, "1")
		Assert-CliResult $invalidConstruction ([int]1) "Invalid benchmark construction-runs:" "Benchmark invalid construction option '$invalidOption'"
		$invalidLookup = Invoke-Cli $benchmarkExecutable @($validStl, "1", $invalidOption)
		Assert-CliResult $invalidLookup ([int]1) "Invalid benchmark lookup-iterations:" "Benchmark invalid lookup option '$invalidOption'"
	}
	$extraBenchmarkArgument = Invoke-Cli $benchmarkExecutable @($validStl, "1", "1", "extra")
	Assert-CliResult $extraBenchmarkArgument ([int]1) "Unexpected benchmark arguments." "Benchmark extra argument handling"
}
finally {
	Remove-Item -LiteralPath $tempDirectory -Recurse -Force
}

Write-Host "Console and benchmark CLI checks passed."
exit 0
