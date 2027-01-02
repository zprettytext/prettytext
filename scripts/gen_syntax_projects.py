#!/usr/bin/env python3
"""Generate per-language tree-sitter vcxproj and register them in the solution.

Usage (from the repository root):
    python scripts/gen_syntax_projects.py

The plugin registry (scripts/syntax_plugins.py) drives everything. Existing
grammar projects (c/cpp/rust/markdown) are kept as-is; the grouped
TreeSitterBasicLanguage / TreeSitterExternLanguage projects are split into one
project per language so each plugin package contains exactly one grammar.

The generated vcxproj files are committed. Re-run this script after editing the
registry. The solution patches are idempotent.
"""

from __future__ import annotations

import pathlib
import re
import sys
import uuid

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parent
sys.path.insert(0, str(HERE))

import syntax_plugins as reg  # noqa: E402

PLUGIN_DIR = ROOT / "3rdparty" / "tree-sitter" / "plugins"
SLN = ROOT / "build" / "PrettyText_New.sln"
SLNX = ROOT / "build" / "PrettyText_New.slnx"

# Solution folder that owns the tree-sitter projects.
UTILS_FOLDER_GUID = "{33F3C637-D997-466F-B0BA-E35AB681F595}"
SLN_PROJECT_TYPE = "{8BC9CEB8-8B4A-11D0-8D11-00A0C91BC942}"

# Solution configurations that every project maps onto x64 / Win32.
_CONFIG_LINES = [
    ("FinalRelease|Any CPU", "FinalRelease|x64"),
    ("FinalRelease|ARM", "FinalRelease|x64"),
    ("FinalRelease|ARM64", "FinalRelease|x64"),
    ("FinalRelease|x64", "FinalRelease|x64"),
    ("FinalRelease|x86", "FinalRelease|Win32"),
    ("Release|Any CPU", "Release|x64"),
    ("Release|ARM", "Release|x64"),
    ("Release|ARM64", "Release|x64"),
    ("Release|x64", "Release|x64"),
    ("Release|x86", "Release|Win32"),
]


def project_guid(name: str) -> str:
    return "{" + str(uuid.uuid5(uuid.NAMESPACE_URL, f"prettytext/syntax/{name}")).upper() + "}"


def rel_from_plugin_dir(repo_rel: str) -> str:
    """Repository-relative path -> path relative to the plugins project dir."""
    import os

    rel = os.path.relpath(ROOT / repo_rel, PLUGIN_DIR)
    return rel.replace("/", "\\")


def vcxproj_xml(plugin: reg.Plugin) -> str:
    sources = "\n".join(
        f'    <ClCompile Include="{rel_from_plugin_dir(src)}">\n'
        f'      <ObjectFileName>$(IntDir)ts_{plugin.id}_{pathlib.Path(src).stem}.obj'
        f'</ObjectFileName>\n'
        f'    </ClCompile>'
        for src in plugin.sources
    )
    includes = ";".join(
        f"$(ProjectDir){rel_from_plugin_dir(inc)}" for inc in plugin.includes
    )
    if includes:
        includes += ";%(AdditionalIncludeDirectories)"
    guid = project_guid(plugin.name)
    return f"""<?xml version="1.0" encoding="utf-8"?>
<Project xmlns="http://schemas.microsoft.com/developer/msbuild/2003" DefaultTargets="Build" ToolsVersion="15.0">
  <ItemGroup Label="ProjectConfigurations">
    <ProjectConfiguration Include="FinalRelease|Win32">
      <Configuration>FinalRelease</Configuration>
      <Platform>Win32</Platform>
    </ProjectConfiguration>
    <ProjectConfiguration Include="FinalRelease|x64">
      <Configuration>FinalRelease</Configuration>
      <Platform>x64</Platform>
    </ProjectConfiguration>
    <ProjectConfiguration Include="Release|Win32">
      <Configuration>Release</Configuration>
      <Platform>Win32</Platform>
    </ProjectConfiguration>
    <ProjectConfiguration Include="Release|x64">
      <Configuration>Release</Configuration>
      <Platform>x64</Platform>
    </ProjectConfiguration>
  </ItemGroup>
  <ItemGroup>
{sources}
  </ItemGroup>
  <PropertyGroup Label="Globals">
    <ProjectGuid>{guid}</ProjectGuid>
    <RootNamespace>{plugin.name}</RootNamespace>
    <Keyword>Win32Proj</Keyword>
    <WindowsTargetPlatformVersion>10.0</WindowsTargetPlatformVersion>
    <ProjectName>{plugin.name}</ProjectName>
  </PropertyGroup>
  <Import Project="$(VCTargetsPath)\\Microsoft.Cpp.Default.props" />
  <PropertyGroup Condition="'$(Configuration)|$(Platform)'=='Release|Win32'" Label="Configuration">
    <ConfigurationType>DynamicLibrary</ConfigurationType>
    <PlatformToolset>v143</PlatformToolset>
    <CharacterSet>Unicode</CharacterSet>
    <WholeProgramOptimization>false</WholeProgramOptimization>
  </PropertyGroup>
  <PropertyGroup Condition="'$(Configuration)|$(Platform)'=='FinalRelease|Win32'" Label="Configuration">
    <ConfigurationType>DynamicLibrary</ConfigurationType>
    <PlatformToolset>v143</PlatformToolset>
    <CharacterSet>Unicode</CharacterSet>
    <WholeProgramOptimization>false</WholeProgramOptimization>
  </PropertyGroup>
  <PropertyGroup Condition="'$(Configuration)|$(Platform)'=='Release|x64'" Label="Configuration">
    <ConfigurationType>DynamicLibrary</ConfigurationType>
    <PlatformToolset>v143</PlatformToolset>
    <CharacterSet>Unicode</CharacterSet>
    <WholeProgramOptimization>false</WholeProgramOptimization>
  </PropertyGroup>
  <PropertyGroup Condition="'$(Configuration)|$(Platform)'=='FinalRelease|x64'" Label="Configuration">
    <ConfigurationType>DynamicLibrary</ConfigurationType>
    <PlatformToolset>v143</PlatformToolset>
    <CharacterSet>Unicode</CharacterSet>
    <WholeProgramOptimization>false</WholeProgramOptimization>
  </PropertyGroup>
  <Import Project="$(VCTargetsPath)\\Microsoft.Cpp.props" />
  <ImportGroup Label="ExtensionSettings">
  </ImportGroup>
  <ImportGroup Label="PropertySheets" Condition="'$(Configuration)|$(Platform)'=='Release|x64'">
    <Import Project="..\\..\\..\\build\\props\\release.props" />
  </ImportGroup>
  <ImportGroup Condition="'$(Configuration)|$(Platform)'=='FinalRelease|x64'" Label="PropertySheets">
    <Import Project="..\\..\\..\\build\\props\\final-release.props" />
  </ImportGroup>
  <ImportGroup Label="PropertySheets" Condition="'$(Configuration)|$(Platform)'=='Release|Win32'" />
  <ImportGroup Label="PropertySheets" Condition="'$(Configuration)|$(Platform)'=='FinalRelease|Win32'" />
  <PropertyGroup Label="UserMacros" />
  <PropertyGroup Condition="'$(Configuration)|$(Platform)'=='Release|Win32'">
    <OutDir>$(SolutionDir)$(Configuration)_2017\\</OutDir>
    <IntDir>$(Configuration)\\$(ProjectName)\\</IntDir>
  </PropertyGroup>
  <PropertyGroup Condition="'$(Configuration)|$(Platform)'=='FinalRelease|Win32'">
    <OutDir>$(SolutionDir)$(Configuration)_2017\\</OutDir>
    <IntDir>$(Configuration)\\$(ProjectName)\\</IntDir>
  </PropertyGroup>
  <ItemDefinitionGroup Condition="'$(Configuration)'=='Release'">
    <ClCompile>
      <AdditionalIncludeDirectories>{includes}</AdditionalIncludeDirectories>
      <PreprocessorDefinitions>WIN32;NDEBUG;_CRT_SECURE_NO_WARNINGS;%(PreprocessorDefinitions)</PreprocessorDefinitions>
      <RuntimeLibrary>MultiThreadedDLL</RuntimeLibrary>
      <PrecompiledHeader>NotUsing</PrecompiledHeader>
      <WarningLevel>TurnOffAllWarnings</WarningLevel>
      <LanguageStandard_C>stdc11</LanguageStandard_C>
      <DisableSpecificWarnings>4251;4275;%(DisableSpecificWarnings)</DisableSpecificWarnings>
      <AdditionalOptions>/bigobj %(AdditionalOptions)</AdditionalOptions>
    </ClCompile>
    <Link>
      <SubSystem>Windows</SubSystem>
      <ImportLibrary>$(IntDir)$(TargetName).lib</ImportLibrary>
      <ProgramDatabaseFile>$(IntDir)$(TargetName).pdb</ProgramDatabaseFile>
    </Link>
  </ItemDefinitionGroup>
  <ItemDefinitionGroup Condition="'$(Configuration)'=='FinalRelease'">
    <ClCompile>
      <AdditionalIncludeDirectories>{includes}</AdditionalIncludeDirectories>
      <PreprocessorDefinitions>WIN32;NDEBUG;_CRT_SECURE_NO_WARNINGS;%(PreprocessorDefinitions)</PreprocessorDefinitions>
      <RuntimeLibrary>MultiThreadedDLL</RuntimeLibrary>
      <PrecompiledHeader>NotUsing</PrecompiledHeader>
      <WarningLevel>TurnOffAllWarnings</WarningLevel>
      <LanguageStandard_C>stdc11</LanguageStandard_C>
      <DisableSpecificWarnings>4251;4275;%(DisableSpecificWarnings)</DisableSpecificWarnings>
      <AdditionalOptions>/bigobj %(AdditionalOptions)</AdditionalOptions>
    </ClCompile>
    <Link>
      <SubSystem>Windows</SubSystem>
      <ImportLibrary>$(IntDir)$(TargetName).lib</ImportLibrary>
      <ProgramDatabaseFile>$(IntDir)$(TargetName).pdb</ProgramDatabaseFile>
    </Link>
  </ItemDefinitionGroup>
  <PropertyGroup Condition="'$(Configuration)|$(Platform)'=='Release|x64'">
    <OutDir>$([System.IO.Path]::GetFullPath('$(MSBuildThisFileDirectory)../../../bin/$(Configuration)/$(Platform)/{reg.PLUGIN_DIR_NAME}'))/</OutDir>
  </PropertyGroup>
  <PropertyGroup Condition="'$(Configuration)|$(Platform)'=='FinalRelease|x64'">
    <OutDir>$([System.IO.Path]::GetFullPath('$(MSBuildThisFileDirectory)../../../bin/$(Configuration)/$(Platform)/{reg.PLUGIN_DIR_NAME}'))/</OutDir>
  </PropertyGroup>
  <Import Project="$(VCTargetsPath)\\Microsoft.Cpp.targets" />
  <ImportGroup Label="ExtensionTargets">
  </ImportGroup>
</Project>
"""


def write_projects() -> list[reg.Plugin]:
    PLUGIN_DIR.mkdir(parents=True, exist_ok=True)
    generated = [reg.PLUGINS_BY_ID[i] for i in reg.GENERATED_PROJECT_IDS]
    for plugin in generated:
        path = PLUGIN_DIR / f"{plugin.name}.vcxproj"
        path.write_text(vcxproj_xml(plugin), encoding="utf-8")
        print(f"wrote {path.relative_to(ROOT)}")
    return generated


def _newline(text: str) -> str:
    return "\r\n" if "\r\n" in text else "\n"


def patch_sln(plugins: list[reg.Plugin]) -> None:
    text = SLN.read_text(encoding="utf-8")
    original = text
    nl = _newline(text)

    anchor = re.search(
        r'Project\("\{8BC9CEB8-8B4A-11D0-8D11-00A0C91BC942\}"\) = "TreeSitterMarkdown".*?EndProject\r?\n',
        text,
        re.DOTALL,
    )
    if anchor is None:
        raise SystemExit("TreeSitterMarkdown project entry not found in PrettyText_New.sln")

    entries = []
    for plugin in plugins:
        guid = project_guid(plugin.name)
        if guid in text:
            continue
        rel = f"..\\3rdparty\\tree-sitter\\plugins\\{plugin.name}.vcxproj"
        entries.append(
            f'Project("{SLN_PROJECT_TYPE}") = "{plugin.name}", "{rel}", "{guid}"'
            + nl
            + "EndProject"
            + nl
        )
    if entries:
        insert_at = anchor.end()
        text = text[:insert_at] + "".join(entries) + text[insert_at:]

    # Project -> configuration mapping.
    config_marker = "GlobalSection(ProjectConfigurationPlatforms)"
    config_start = text.index(config_marker)
    config_end = text.index("EndGlobalSection", config_start)
    config_lines = []
    for plugin in plugins:
        guid = project_guid(plugin.name)
        if f"{guid}.Release|Any CPU.ActiveCfg" in text:
            continue
        for sol, proj in _CONFIG_LINES:
            config_lines.append(f"\t\t{guid}.{sol}.ActiveCfg = {proj}" + nl)
            config_lines.append(f"\t\t{guid}.{sol}.Build.0 = {proj}" + nl)
    if config_lines:
        text = text[:config_end] + "".join(config_lines) + text[config_end:]

    # Nested under the Utils solution folder.
    nested_marker = "GlobalSection(NestedProjects)"
    nested_start = text.index(nested_marker)
    nested_end = text.index("EndGlobalSection", nested_start)
    nested_lines = []
    for plugin in plugins:
        guid = project_guid(plugin.name)
        if f"{guid} = {UTILS_FOLDER_GUID}" in text:
            continue
        nested_lines.append(f"\t\t{guid} = {UTILS_FOLDER_GUID}" + nl)
    if nested_lines:
        text = text[:nested_end] + "".join(nested_lines) + text[nested_end:]

    if text != original:
        SLN.write_text(text, encoding="utf-8")
        print(f"patched {SLN.relative_to(ROOT)}")
    else:
        print(f"unchanged {SLN.relative_to(ROOT)}")


def patch_slnx(plugins: list[reg.Plugin]) -> None:
    text = SLNX.read_text(encoding="utf-8")
    original = text

    marker = '<Folder Name="/thirdparty/tree-siter/">'
    folder_start = text.index(marker)
    folder_end = text.index("</Folder>", folder_start)

    entries = []
    for plugin in plugins:
        guid = project_guid(plugin.name)
        bare = guid.strip("{}").lower()
        if bare in text:
            continue
        rel = f"../3rdparty/tree-sitter/plugins/{plugin.name}.vcxproj"
        entries.append(
            f'    <Project Path="{rel}" Id="{bare}">\n'
            f'      <Platform Solution="*|ARM" Project="x64" />\n'
            f'      <Platform Solution="*|ARM64" Project="x64" />\n'
            f"    </Project>\n"
        )
    if entries:
        text = text[:folder_end] + "".join(entries) + text[folder_end:]

    if text != original:
        SLNX.write_text(text, encoding="utf-8")
        print(f"patched {SLNX.relative_to(ROOT)}")
    else:
        print(f"unchanged {SLNX.relative_to(ROOT)}")


def main() -> None:
    plugins = write_projects()
    patch_sln(plugins)
    patch_slnx(plugins)


if __name__ == "__main__":
    main()
