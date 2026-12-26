param(
	[string]$OutputPath = "$PSScriptRoot\GeometricHashTable-x64-binaries.zip"
)

$ErrorActionPreference = "Stop"
$outputPath = [System.IO.Path]::GetFullPath($OutputPath)
$stagingRoot = Join-Path ([System.IO.Path]::GetTempPath()) "GeometricHashTable-$([guid]::NewGuid().ToString('N'))"
$binaryExtensions = @(".exe", ".dll", ".lib", ".pdb")

try {
	New-Item -ItemType Directory -Path $stagingRoot -Force | Out-Null

	foreach ($configuration in @("Debug", "Release")) {
		$sourceDirectory = Join-Path $PSScriptRoot "x64\$configuration"
		if (-not (Test-Path -LiteralPath $sourceDirectory -PathType Container)) {
			throw "Build output directory not found: $sourceDirectory"
		}

		$files = @(Get-ChildItem -LiteralPath $sourceDirectory -File | Where-Object {
			$binaryExtensions -contains $_.Extension
		})
		if (-not ($files | Where-Object { $_.Extension -eq ".exe" })) {
			throw "No executables found in build output directory: $sourceDirectory"
		}

		$configurationDirectory = Join-Path $stagingRoot $configuration
		New-Item -ItemType Directory -Path $configurationDirectory -Force | Out-Null
		$files | Copy-Item -Destination $configurationDirectory
	}

	$outputDirectory = Split-Path -Parent $outputPath
	New-Item -ItemType Directory -Path $outputDirectory -Force | Out-Null
	Compress-Archive -Path (Join-Path $stagingRoot "*") -DestinationPath $outputPath -Force
	Write-Host "Packaged x64 Debug and Release binaries: $outputPath"
}
finally {
	if (Test-Path -LiteralPath $stagingRoot) {
		Remove-Item -LiteralPath $stagingRoot -Recurse -Force
	}
}
