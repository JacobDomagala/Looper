#include "file_manager.hpp"
#include "utils/assert.hpp"

#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION

#include <fstream>
#include <stb_image.h>

#ifdef _WIN32
#define NOMINMAX
#include <Windows.h>
#endif //  WIN

namespace looper {

std::vector< char >
FileManager::ReadBinaryFile(const std::filesystem::path& path)
{
   return ReadBinaryFile(std::string_view{path.string()});
}

std::vector< char >
FileManager::ReadBinaryFile(std::string_view fileName)
{
   std::ifstream fileHandle(std::string{fileName}, std::ios::binary);

   utils::Assert(fileHandle.is_open(),
                 fmt::format("FileManager::ReadBinaryFile -> {} can't be opened!", fileName));

   const auto size = std::filesystem::file_size(fileName);

   utils::Assert(size, fmt::format("FileManager::ReadBinaryFile -> {} is empty!", fileName));

   std::vector< char > buffer(size);

   fileHandle.read(buffer.data(), static_cast< std::streamsize >(size));

   return buffer;
}

std::string
FileManager::ReadFile(const std::string& fileName, [[maybe_unused]] FileType type)
{
   std::ifstream fileHandle = {};
   fileHandle.open(fileName.c_str(), std::ifstream::in);

   if (!fileHandle.is_open())
   {
      Logger::Fatal("FileManager::ReadFile -> {} can't be opened!", fileName);
   }

   std::string returnVal((std::istreambuf_iterator< char >(fileHandle)),
                         std::istreambuf_iterator< char >());
   fileHandle.close();

   if (returnVal.empty())
   {
      Logger::Fatal("FileManager::ReadFile -> {} is empty!", fileName);
   }

   return returnVal;
}

FileManager::ImageData
FileManager::LoadImageData(std::string_view fileName, int32_t desiredChannels)
{
   const auto pathToImage = std::filesystem::path(IMAGES_DIR / fileName).string();
   const int force_channels = desiredChannels == 1 ? STBI_grey : STBI_rgb_alpha;
   int w = 0;
   int h = 0;
   int n = 0;

   ImageHandleType textureData(stbi_load(pathToImage.c_str(), &w, &h, &n, force_channels),
                               stbi_image_free);

   if (!textureData)
   {
      Logger::Fatal("FileManager::LoadImage -> {} can't be opened!", pathToImage);
   }

   return {
      .m_bytes = std::move(textureData),
      .m_size = {w, h},
      .m_format = n,
      .m_channels = force_channels,
   };
}

nlohmann::json
FileManager::LoadJsonFile(std::string_view pathToFile)
{
   std::ifstream jsonFile(std::string{pathToFile});

   if (!jsonFile.is_open())
   {
      Logger::Fatal("FileManager::LoadJsonFile -> {} can't be opened!",
                   pathToFile);
   }

   nlohmann::json json;
   jsonFile >> json;

   if (json.is_null())
   {
      Logger::Fatal("FileManager::LoadJsonFile -> {} is empty!", pathToFile);
   }

   return json;
}

void
FileManager::SaveJsonFile(std::string_view pathToFile, const nlohmann::json& json)
{
   std::ofstream jsonFile(std::string{pathToFile});

   jsonFile << json;
}

std::string
FileManager::FileDialog(const std::filesystem::path& defaultPath,
                        const std::vector< std::pair< std::string, std::string > >& fileTypes,
                        bool save)
{
   constexpr auto FILE_DIALOG_MAX_BUFFER = 16384;

#ifdef _WIN32
   //////////////////////////////////////////////
   ///////     Generate file filter       ///////
   //////////////////////////////////////////////
   std::string filter;

   if (!save && fileTypes.size() > 1)
   {
      auto generateFormats = [](const auto& filterTypes) {
         std::string buffer;
         for (size_t i = 0; i < filterTypes.size(); ++i)
         {
            buffer.append(
               fmt::format("*.{}{}", filterTypes[i].second, i < filterTypes.size() - 1 ? ";" : ""));
         }

         return buffer;
      };

      // There could be a simpler way to insert \0 mid string
      // Doesn't seem to work with fmt::format sadly
      const auto formats = generateFormats(fileTypes);
      filter.append(fmt::format("Supported file types ({})", formats));
      filter.push_back('\0');
      filter.append(fmt::format("{}", formats));
      filter.push_back('\0');
   }

   for (const auto& [description, extension] : fileTypes)
   {
      // Same as above, need to explicitly push_back \0
      filter.append(fmt::format("{} (*.{})", description, extension));
      filter.push_back('\0');
      filter.append(fmt::format("*.{}", extension));
      filter.push_back('\0');
   }


   filter.push_back('\0');

   const auto size =
      MultiByteToWideChar(CP_UTF8, 0, filter.c_str(), static_cast< int >(filter.size()), NULL, 0);
   std::wstring wfilter(size, 0);
   MultiByteToWideChar(CP_UTF8, 0, filter.c_str(), static_cast< int >(filter.size()),
                       wfilter.data(), size);


   //////////////////////////////////////////////
   ///////      Open file dialog          ///////
   //////////////////////////////////////////////

   std::wstring fileDialogBuffer(FILE_DIALOG_MAX_BUFFER, 0);
   const auto directoryWstring = defaultPath.wstring();

   OPENFILENAMEW ofn = {0};
   ofn.lStructSize = sizeof(OPENFILENAMEW);
   ofn.lpstrInitialDir = directoryWstring.c_str();
   ofn.lpstrFile = fileDialogBuffer.data();
   ofn.nMaxFile = FILE_DIALOG_MAX_BUFFER;
   ofn.nFilterIndex = 1;
   ofn.lpstrFilter = wfilter.c_str();

   if (save)
   {
      ofn.Flags = OFN_EXPLORER | OFN_PATHMUSTEXIST | OFN_OVERWRITEPROMPT;

      if (!GetSaveFileNameW(&ofn))
      {
         return {};
      }
   }
   else
   {
      ofn.Flags = OFN_EXPLORER | OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST;

      if (!GetOpenFileNameW(&ofn))
      {
         return {};
      }
   }

   std::string result;

   const auto tmpSize = static_cast< int >(wcslen(fileDialogBuffer.c_str()));
   assert(tmpSize > 0);

   auto filenameSize =
      WideCharToMultiByte(CP_UTF8, 0, fileDialogBuffer.c_str(), tmpSize, NULL, 0, NULL, NULL);
   result.resize(filenameSize, 0);

   WideCharToMultiByte(CP_UTF8, 0, fileDialogBuffer.c_str(), tmpSize, result.data(), filenameSize,
                       NULL, NULL);

   return result;
#elif defined(__APPLE__)
   auto const shellSingleQuote = [](const std::string& value) {
      std::string quoted = "'";
      for (const char ch : value)
      {
         if (ch == '\'')
         {
            quoted.append("'\\''");
         }
         else
         {
            quoted.push_back(ch);
         }
      }
      quoted.push_back('\'');
      return quoted;
   };

   auto const appleScriptQuote = [](const std::string& value) {
      std::string quoted = "\"";
      for (const char ch : value)
      {
         if (ch == '\\' || ch == '"')
         {
            quoted.push_back('\\');
         }
         quoted.push_back(ch);
      }
      quoted.push_back('"');
      return quoted;
   };

   std::filesystem::path initialDir = defaultPath;
   std::string defaultName;
   if (!std::filesystem::is_directory(defaultPath))
   {
      initialDir = defaultPath.parent_path();
      defaultName = defaultPath.filename().string();
   }

   std::string script = save ? "POSIX path of (choose file name" : "POSIX path of (choose file";

   if (!save && !fileTypes.empty())
   {
      script.append(" of type {");
      for (size_t i = 0; i < fileTypes.size(); ++i)
      {
         if (i > 0U)
         {
            script.append(", ");
         }
         script.append(appleScriptQuote(fileTypes.at(i).second));
      }
      script.push_back('}');
   }

   if (!initialDir.empty() && std::filesystem::exists(initialDir))
   {
      script.append(fmt::format(" default location POSIX file {}", appleScriptQuote(initialDir.string())));
   }

   if (save && !defaultName.empty())
   {
      script.append(fmt::format(" default name {}", appleScriptQuote(defaultName)));
   }

   script.push_back(')');

   const auto cmd = fmt::format("osascript -e {} 2>/dev/null", shellSingleQuote(script));

   // NOLINTNEXTLINE
   auto* output = popen(cmd.c_str(), "r");
   assert(output); // NOLINT

   std::string buffer(FILE_DIALOG_MAX_BUFFER, 0);
   if (fgets(buffer.data(), FILE_DIALOG_MAX_BUFFER, output))
   {
      buffer.resize(strcspn(buffer.c_str(), "\n"));
   }
   else
   {
      buffer = "";
   }

   pclose(output);

   return buffer;
#else


   auto const shellSingleQuote = [](const std::string& value) {
      std::string quoted = "'";
      for (const char ch : value)
      {
         if (ch == '\'')
         {
            quoted.append("'\\''");
         }
         else
         {
            quoted.push_back(ch);
         }
      }
      quoted.push_back('\'');
      return quoted;
   };

   std::string initialPath = defaultPath.string();
   if (std::filesystem::is_directory(defaultPath) && !initialPath.empty()
       && initialPath.back() != '/')
   {
      initialPath.push_back('/');
   }

   std::string filterArgs;
   if (!save && fileTypes.size() > 1U)
   {
      std::string allPatterns;
      for (const auto& [description, extension] : fileTypes)
      {
         (void)description;
         allPatterns.append(fmt::format(" *.{}", extension));
      }
      filterArgs.append(
         fmt::format(" --file-filter={}", shellSingleQuote("Supported files |" + allPatterns)));
   }
   for (const auto& [description, extension] : fileTypes)
   {
      filterArgs.append(fmt::format(" --file-filter={}",
                                    shellSingleQuote(fmt::format("{} | *.{}", description, extension))));
   }

   const auto cmd = fmt::format(
      "GSK_RENDERER=cairo zenity --file-selection --filename={} {}{} 2>/dev/null",
      shellSingleQuote(initialPath), save ? "--save" : "", filterArgs);

   // NOLINTNEXTLINE
   auto* output = popen(cmd.c_str(), "r");
   assert(output); // NOLINT

   std::string buffer(FILE_DIALOG_MAX_BUFFER, 0);
   if (fgets(buffer.data(), FILE_DIALOG_MAX_BUFFER, output))
   {
      // Trim both the newline and the unused buffer, so path operations use the filename length.
      buffer.resize(strcspn(buffer.c_str(), "\n"));
   }
   else
   {
      buffer = "";
   }

   pclose(output);

   return buffer;
#endif
}

} // namespace looper
