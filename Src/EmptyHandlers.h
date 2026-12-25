#pragma once

#include <functional>
#include <string>
#include <vector>

/// Event handlers without content, which C++Builder removes when it saves a unit.
namespace handlers {

/// The bytes of the files of a form.
struct Unit {
    std::string form;
    std::string header;
    std::string source;
};

/// Which of the methods something outside of the unit uses.
using FindUsed = std::function<std::vector<std::string>(const std::string& className, const std::string& variable,
                                                        const std::vector<std::string>& methods)>;

/// Removes the empty event handlers of the form from its files and returns their names. Those that are still used
/// stay, unlike in C++Builder, which would leave code that does not compile. Throws xml::Error if a file is not
/// understood for certain; the unit is then as it was.
///
/// @param saved  The source on the disk, or nullptr. With a method that is not in it the lines go that were added
///               together with the method.
std::vector<std::string> RemoveEmpty(Unit& unit, const std::string* saved, const FindUsed& findUsed);

} // namespace handlers
