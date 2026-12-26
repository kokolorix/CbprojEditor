#pragma once

#include <string>
#include <vector>

#include "Project.h"
#include "ToolCommand.h"

/// Tries out the commands of a build event as MSBuild runs them for one configuration and platform.
namespace events {

/// The macros that C++Builder has for them.
const std::vector<tools::Placeholder>& Macros();

/// The macros, then the properties of the project and the environment.
///
/// @param project    With the configuration and the platform as the active ones.
/// @param evaluated  See EvaluateProject().
tools::Values Values(const Project& project, const std::vector<Property>& evaluated);

/// The commands with the values in them. What has none is empty, as it is for MSBuild, but a remark at the top names it.
std::wstring Resolve(const std::wstring& commands, const tools::Values& values);

/// @param event  One of options::kEvents.
tools::Call Prepare(const std::wstring& commands, const tools::Values& values, std::wstring_view event);

} // namespace events
