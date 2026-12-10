// https://github.com/rxzz0/MappingExtensions/blob/main/src/main.cpp
// Refactored and updated to 1.24.0+ by rcelyte

#include <scotland2/shared/loader.hpp>

#include <BeatmapDataLoaderVersion2_6_0AndEarlier/BeatmapDataLoaderVersion2_6_0AndEarlier.hpp>
#include <BeatmapDataLoaderVersion3/BeatmapDataLoaderVersion3.hpp>
#include <BeatmapSaveDataVersion2_6_0AndEarlier/BeatmapSaveDataVersion2_6_0AndEarlier.hpp>
#include <BeatmapSaveDataVersion3/BeatmapSaveDataVersion3.hpp>
#include <BeatmapSaveDataVersion4/BeatmapSaveDataVersion4.hpp>
#include <GlobalNamespace/BeatmapCharacteristicExtensions.hpp>
#include <GlobalNamespace/BeatmapData.hpp>
#include <GlobalNamespace/BeatmapObjectsInTimeRowProcessor.hpp>
#include <GlobalNamespace/BeatmapObjectSpawnMovementData.hpp>
#include <GlobalNamespace/ColorNoteVisuals.hpp>
#include <GlobalNamespace/EnvironmentKeywords.hpp>
#include <GlobalNamespace/GameplayCoreSceneSetupData.hpp>
#include <GlobalNamespace/NoteBasicCutInfoHelper.hpp>
#include <GlobalNamespace/NoteCutDirectionExtensions.hpp>
#include <GlobalNamespace/NoteData.hpp>
#include <GlobalNamespace/NoteSpawnData.hpp>
#include <GlobalNamespace/ObstacleSpawnData.hpp>
#include <GlobalNamespace/ObstacleController.hpp>
#include <GlobalNamespace/ObstacleData.hpp>
#include <GlobalNamespace/SliderData.hpp>
#include <GlobalNamespace/SliderMeshController.hpp>
#include <GlobalNamespace/StaticBeatmapObjectSpawnMovementData.hpp>
#include <GlobalNamespace/WaypointData.hpp>
#include <System/Collections/Generic/LinkedList_1.hpp>
#include <System/Collections/Generic/LinkedListNode_1.hpp>
#include <cmath>
#include <System/Diagnostics/Stopwatch.hpp>
#include <UnityEngine/Quaternion.hpp>
#include <UnityEngine/Vector2.hpp>
#include <UnityEngine/Vector3.hpp>


#include <beatsaber-hook/shared/api.hpp>
#include <beatsaber-hook/shared/hooking.hpp>
#include <beatsaber-hook/shared/safeptr.hpp>
#include <songcore/shared/SongCore.hpp>

constexpr bool UseOrigHooks = true;

const Paper::ConstLoggerContext<18> logger = {"MappingExtensions"};

static const std::string_view requirementNames[] = {
	"Mapping Extensions",
	"Mapping Extensions-Precision Placement",
	"Mapping Extensions-Extra Note Angles",
	"Mapping Extensions-More Lanes",
};

static bool active = false;
MAKE_HOOK_MATCH(GameplayCoreSceneSetupData_LoadTransformedBeatmapDataAsync, &GlobalNamespace::GameplayCoreSceneSetupData::LoadTransformedBeatmapDataAsync,
		System::Threading::Tasks::Task*, GlobalNamespace::GameplayCoreSceneSetupData *const self) {
	active = [self]() -> bool {
		auto *const beatmapLevel = i2c::try_cast<SongCore::SongLoader::CustomBeatmapLevel*>(self->beatmapLevel);
		if(beatmapLevel == nullptr) {
			logger.warn("level missing SongCore metadata");
			return false;
		}
		const std::optional<std::reference_wrapper<SongCore::CustomJSONData::CustomSaveDataInfo>> info = beatmapLevel->get_CustomSaveDataInfo();
		if(!info.has_value()) {
			logger.warn("get_CustomSaveDataInfo() failed");
			return false;
		}
		const auto characteristic = self->beatmapKey.characteristic;
		const auto custom = SongCore::API::Characteristics::GetCharacteristic(characteristic);
		const std::string characteristicName = custom ? custom->serializedName :
			std::string(GlobalNamespace::BeatmapCharacteristicExtensions::SerializedName(characteristic));
		const auto details = info->get().TryGetCharacteristicAndDifficulty(characteristicName, self->beatmapKey.difficulty);
		if(!details.has_value()) {
			logger.warn("No difficulty metadata for characteristic {} difficulty {}", characteristicName, static_cast<int>(self->beatmapKey.difficulty.value__));
			return false;
		}
		for(const std::string &req : details->get().requirements) {
			for(const std::string_view name : requirementNames)
				if(req == name)
					return true;
		}
		return false;
	}();
	if (active) {
		self->_enableBeatmapDataCaching = false;
	}
	return GameplayCoreSceneSetupData_LoadTransformedBeatmapDataAsync(self);
}

[[clang::no_destroy]] thread_local static std::function<void(GlobalNamespace::BeatmapObjectData*)> restoreHook =
	[](GlobalNamespace::BeatmapObjectData*) {};
MAKE_HOOK_MATCH(BeatmapData_AddBeatmapObjectData, &GlobalNamespace::BeatmapData::AddBeatmapObjectData, void, GlobalNamespace::BeatmapData *const self, GlobalNamespace::BeatmapObjectData *const beatmapObjectData) {
	restoreHook(beatmapObjectData);
	BeatmapData_AddBeatmapObjectData(self, beatmapObjectData);
}

template<class TData> struct LayerCache {
	template<class> struct RestoreData;
	template<> struct RestoreData<GlobalNamespace::NoteData> {
		GlobalNamespace::NoteLineLayer noteLineLayer;
		GlobalNamespace::NoteCutDirection cutDirection;
		RestoreData(BeatmapSaveDataVersion2_6_0AndEarlier::NoteData *const from) : noteLineLayer(from->get_lineLayer().value__), cutDirection(from->get_cutDirection().value__) {}
		RestoreData(BeatmapSaveDataVersion3::ColorNoteData *const from) : noteLineLayer(from->get_layer()), cutDirection(from->get_cutDirection().value__) {}
		RestoreData(BeatmapSaveDataVersion3::BombNoteData *const from) : noteLineLayer(from->get_layer()), cutDirection(0) {}
		void apply(GlobalNamespace::NoteData *const data) {
			data->noteLineLayer = this->noteLineLayer;
			data->cutDirection = this->cutDirection;
		}
	};
	template<> struct RestoreData<GlobalNamespace::ObstacleData> {
		GlobalNamespace::NoteLineLayer lineLayer;
		int32_t height;
		RestoreData(BeatmapSaveDataVersion2_6_0AndEarlier::ObstacleData *const from) : lineLayer(0), height(0) {
			const int32_t type = from->get_type().value__;
			if(type < 1000 || type > 4005000)
				return;
			const bool preciseStart = (type >= 4001);
			this->lineLayer = preciseStart * ((type - 4001) % 1000) * 5000 / 750 + 1334;
			this->height = (preciseStart ? (type - 4001) / 1000 : type - 1000) * 5 + 1000;
		}
		RestoreData(BeatmapSaveDataVersion3::ObstacleData *const from) : lineLayer(from->get_layer()), height(0) {}
		void apply(GlobalNamespace::ObstacleData *const data) {
			if(this->lineLayer.value__ != 0)
				data->lineLayer = this->lineLayer;
			if(this->height != 0)
				data->height = this->height;
		}
	};
	template<> struct RestoreData<GlobalNamespace::SliderData> {
		GlobalNamespace::NoteLineLayer headLineLayer, tailLineLayer;
		RestoreData(BeatmapSaveDataVersion2_6_0AndEarlier::SliderData *const from) : headLineLayer(from->get_headLineLayer().value__), tailLineLayer(from->get_tailLineLayer().value__) {}
		RestoreData(BeatmapSaveDataVersion3::SliderData *const from) : headLineLayer(from->get_headLayer()), tailLineLayer(from->get_tailLayer()) {}
		RestoreData(BeatmapSaveDataVersion3::BurstSliderData *const from) : headLineLayer(from->get_headLayer()), tailLineLayer(from->get_tailLayer()) {}
		void apply(GlobalNamespace::SliderData *const data) {
			data->headLineLayer = this->headLineLayer;
			data->headBeforeJumpLineLayer = this->headLineLayer;
			data->tailLineLayer = this->tailLineLayer;
			data->tailBeforeJumpLineLayer = this->tailLineLayer;
		}
	};
	template<> struct RestoreData<GlobalNamespace::WaypointData> {
		GlobalNamespace::NoteLineLayer lineLayer;
		RestoreData(BeatmapSaveDataVersion2_6_0AndEarlier::WaypointData *const from) : lineLayer(from->get_lineLayer().value__) {}
		RestoreData(BeatmapSaveDataVersion3::WaypointData *const from) : lineLayer(from->get_layer()) {}
		void apply(GlobalNamespace::WaypointData *const data) {
			data->lineLayer = this->lineLayer;
		}
	};

	using TIdent = std::array<uint8_t, sizeof(TData) - sizeof(System::Object)>;
	static inline TIdent ident(const TData *const data) {
		TIdent out;
		const std::span view = std::span(reinterpret_cast<const uint8_t*>(data), sizeof(*data)).subspan(sizeof(*data) - out.size());
		std::copy(view.begin(), view.end(), out.data());
		return out;
	}

	std::vector<std::pair<TIdent, RestoreData<TData>>> cache;
	std::vector<bool> matched;
	size_t head = 0, failCount = 0;

	LayerCache(const LayerCache&) = delete;
	template<class TFrom, class TConverter> LayerCache(System::Collections::Generic::List_1<TFrom*> *const list, safe_ptr<TConverter*> converter) :
			matched(static_cast<uint32_t>(list->get_Count())) {
		i2c::cast<GlobalNamespace::BpmTimeProcessor*>(converter.ptr()->_bpmTimeProcessor)->Reset();
		converter.ptr()->_rotationTimeProcessor->Reset();
		this->cache.reserve(matched.size());
		for(int32_t i = 0; i < static_cast<int32_t>(matched.size()); ++i) {
			TFrom *const item = list->get_Item(i);
			if(TData *const data = i2c::try_cast<TData*>(converter->Convert(item)))
				cache.emplace_back(ident(data), RestoreData<TData>(item));
		}
	}

	bool restore(TData *const data) {
		for(size_t i = head; i < cache.size(); ++i) {
			if(matched[i] || cache[i].first != ident(data))
				continue;
			matched[i] = true;
			if(i == head) {
				do {
					++head;
				} while(head < cache.size() && matched[head]);
			}
			cache[i].second.apply(data);
			return true;
		}
		++failCount;
		return false;
	}
};

using V2Loader = BeatmapDataLoaderVersion2_6_0AndEarlier::BeatmapDataLoader;
namespace V2Save = BeatmapSaveDataVersion2_6_0AndEarlier;

static thread_local bool restoreV2 = false;
static thread_local size_t convertedV2Notes = 0, convertedV2Walls = 0;

static void RestoreV2Note(GlobalNamespace::NoteData* note, V2Save::NoteData* source) {
	note->set_lineIndex(source->get_lineIndex());
	LayerCache<GlobalNamespace::NoteData>::RestoreData<GlobalNamespace::NoteData>(source).apply(note);
}

static void RestoreV2Wall(GlobalNamespace::ObstacleData* wall, V2Save::ObstacleData* source) {
	wall->lineIndex = source->get_lineIndex();
	wall->width = source->get_width();
	LayerCache<GlobalNamespace::ObstacleData>::RestoreData<GlobalNamespace::ObstacleData>(source).apply(wall);
}


MAKE_HOOK_MATCH(V2ConvertNote, &V2Loader::ColorNoteConverter::Convert, GlobalNamespace::BeatmapObjectData*,
		V2Loader::ColorNoteConverter* self, V2Save::NoteData* source) {
	auto* object = V2ConvertNote(self, source);
	if (restoreV2) {
		if (auto* note = i2c::try_cast<GlobalNamespace::NoteData*>(object)) {
			RestoreV2Note(note, source);
			++convertedV2Notes;
		}
	}
	return object;
}

MAKE_HOOK_MATCH(V2ConvertObstacle, &V2Loader::ObstacleConverter::Convert, GlobalNamespace::ObstacleData*,
		V2Loader::ObstacleConverter* self, V2Save::ObstacleData* source) {
	auto* wall = V2ConvertObstacle(self, source);
	if (restoreV2 && wall) {
		RestoreV2Wall(wall, source);
		++convertedV2Walls;
	}
	return wall;
}

MAKE_HOOK_MATCH(V2ConvertSlider, &V2Loader::SliderConverter::Convert, GlobalNamespace::SliderData*,
		V2Loader::SliderConverter* self, V2Save::SliderData* source) {
	auto* slider = V2ConvertSlider(self, source);
	if (restoreV2 && slider) {
		slider->headLineIndex = source->get_headLineIndex();
		slider->tailLineIndex = source->get_tailLineIndex();
		LayerCache<GlobalNamespace::SliderData>::RestoreData<GlobalNamespace::SliderData>(source).apply(slider);
	}
	return slider;
}

MAKE_HOOK_MATCH(V2ConvertWaypoint, &V2Loader::WaypointConverter::Convert, GlobalNamespace::WaypointData*,
		V2Loader::WaypointConverter* self, V2Save::WaypointData* source) {
	auto* waypoint = V2ConvertWaypoint(self, source);
	if (restoreV2 && waypoint) {
		waypoint->lineIndex = source->get_lineIndex();
		LayerCache<GlobalNamespace::WaypointData>::RestoreData<GlobalNamespace::WaypointData>(source).apply(waypoint);
	}
	return waypoint;
}

// Some 1.45.3 loader paths inline the per-object converters. Validate the
// returned object sequence against the source before restoring that path.
template<class Source, class Runtime>
static bool RestoreV2Sequence(System::Collections::Generic::List_1<Source*>* sourceList,
		const std::vector<Runtime*>& objects, GlobalNamespace::BpmTimeProcessor* bpm,
		void (*restore)(Runtime*, Source*)) {
	if (static_cast<size_t>(sourceList->get_Count()) != objects.size())
		return false;
	std::vector<Source*> sources;
	sources.reserve(objects.size());
	for (int32_t i = 0; i < sourceList->get_Count(); ++i)
		sources.push_back(sourceList->get_Item(i));
	std::stable_sort(sources.begin(), sources.end(), [](Source* a, Source* b) {
		return a->get_time() < b->get_time();
	});
	bpm->Reset();
	for (size_t i = 0; i < objects.size(); ++i) {
		const float expected = bpm->ConvertBeatToTime(sources[i]->get_time());
		if (std::abs(objects[i]->get_time() - expected) > 0.001f)
			return false;
		if constexpr (std::is_same_v<Runtime, GlobalNamespace::NoteData>) {
			const auto type = sources[i]->get_type().value__;
			const auto color = objects[i]->get_colorType().value__;
			if ((type == 0 || type == 1) && type != color)
				return false;
		}
	}
	for (size_t i = 0; i < objects.size(); ++i)
		restore(objects[i], sources[i]);
	return true;
}

MAKE_HOOK_MATCH(BeatmapDataLoaderVersion2_6_0AndEarlier_BeatmapDataLoader_GetBeatmapDataFromSaveData,
		&BeatmapDataLoaderVersion2_6_0AndEarlier::BeatmapDataLoader::GetBeatmapDataFromSaveData, GlobalNamespace::BeatmapData*,
		BeatmapSaveDataVersion2_6_0AndEarlier::BeatmapSaveData *const beatmapSaveData, BeatmapSaveDataVersion4::LightshowSaveData *const defaultLightshowSaveData,
		const GlobalNamespace::BeatmapDifficulty beatmapDifficulty, const float startBpm, const bool loadingForDesignatedEnvironment,
		GlobalNamespace::EnvironmentKeywords *const environmentKeywords, GlobalNamespace::IEnvironmentLightGroups *const environmentLightGroups,
		GlobalNamespace::PlayerSpecificSettings *const playerSpecificSettings, GlobalNamespace::IBeatmapLightEventConverter *const lightEventConverter) {
	struct RestoreScope {
		bool previous;
		~RestoreScope() { restoreV2 = previous; }
	} scope{restoreV2};
	restoreV2 = active;
	convertedV2Notes = convertedV2Walls = 0;
	auto* result = BeatmapDataLoaderVersion2_6_0AndEarlier_BeatmapDataLoader_GetBeatmapDataFromSaveData(
		beatmapSaveData, defaultLightshowSaveData, beatmapDifficulty, startBpm, loadingForDesignatedEnvironment,
		environmentKeywords, environmentLightGroups, playerSpecificSettings, lightEventConverter);
	if (!restoreV2 || !result)
		return result;

	std::vector<GlobalNamespace::NoteData*> notes;
	std::vector<GlobalNamespace::ObstacleData*> walls;
	for (auto* node = result->get_allBeatmapDataItems()->get_First(); node; node = node->get_Next()) {
		auto* item = node->get_Value();
		if (auto* note = i2c::try_cast<GlobalNamespace::NoteData*>(item))
			notes.push_back(note);
		else if (auto* wall = i2c::try_cast<GlobalNamespace::ObstacleData*>(item))
			walls.push_back(wall);
	}
	if (convertedV2Notes == notes.size() && convertedV2Walls == walls.size())
		return result;
	safe_ptr<GlobalNamespace::BpmTimeProcessor*> bpm =
		GlobalNamespace::BpmTimeProcessor::New_ctor(startBpm, beatmapSaveData->get_events()->i___System__Collections__Generic__IReadOnlyList_1_T_());
	const bool notesRestored = convertedV2Notes == notes.size() ||
		RestoreV2Sequence(beatmapSaveData->get_notes(), notes, bpm.ptr(), RestoreV2Note);
	const bool wallsRestored = convertedV2Walls == walls.size() ||
		RestoreV2Sequence(beatmapSaveData->get_obstacles(), walls, bpm.ptr(), RestoreV2Wall);
	if (!notesRestored || !wallsRestored)
		logger.warn("Some v2 precision coordinates could not be restored: notes={}, walls={}", notesRestored, wallsRestored);
	return result;
}

MAKE_HOOK_MATCH(BeatmapDataLoaderVersion3_BeatmapDataLoader_GetBeatmapDataFromSaveData, &BeatmapDataLoaderVersion3::BeatmapDataLoader::GetBeatmapDataFromSaveData,
		GlobalNamespace::BeatmapData*, BeatmapSaveDataVersion3::BeatmapSaveData *const beatmapSaveData, BeatmapSaveDataVersion4::LightshowSaveData *const defaultLightshowSaveData,
		const GlobalNamespace::BeatmapDifficulty beatmapDifficulty, const float startBpm, const bool loadingForDesignatedEnvironment,
		GlobalNamespace::EnvironmentKeywords *const environmentKeywords, GlobalNamespace::IEnvironmentLightGroups *const environmentLightGroups,
		GlobalNamespace::PlayerSpecificSettings *const playerSpecificSettings, GlobalNamespace::IBeatmapLightEventConverter *const lightEventConverter,
		System::Diagnostics::Stopwatch *const stopwatch) {
	if(!active)
		return BeatmapDataLoaderVersion3_BeatmapDataLoader_GetBeatmapDataFromSaveData(beatmapSaveData, defaultLightshowSaveData, beatmapDifficulty,
			startBpm, loadingForDesignatedEnvironment, environmentKeywords, environmentLightGroups, playerSpecificSettings, lightEventConverter, stopwatch);
	safe_ptr<GlobalNamespace::BpmTimeProcessor*> bpmState =
		GlobalNamespace::BpmTimeProcessor::New_ctor(startBpm, beatmapSaveData->bpmEvents->i___System__Collections__Generic__IReadOnlyList_1_T_());
	safe_ptr<GlobalNamespace::RotationTimeProcessor*> rotationState =
		GlobalNamespace::RotationTimeProcessor::New_ctor(beatmapSaveData->rotationEvents->i___System__Collections__Generic__IReadOnlyList_1_T_());
	LayerCache<GlobalNamespace::NoteData> bombCache(beatmapSaveData->bombNotes,
		safe_ptr(BeatmapDataLoaderVersion3::BeatmapDataLoader::BombNoteConverter::New_ctor(bpmState.ptr(), rotationState.ptr())));
	LayerCache<GlobalNamespace::NoteData> noteCache(beatmapSaveData->colorNotes,
		safe_ptr(BeatmapDataLoaderVersion3::BeatmapDataLoader::ColorNoteConverter::New_ctor(bpmState.ptr(), rotationState.ptr())));
	LayerCache<GlobalNamespace::ObstacleData> obstacleCache(beatmapSaveData->obstacles,
		safe_ptr(BeatmapDataLoaderVersion3::BeatmapDataLoader::ObstacleConverter::New_ctor(bpmState.ptr(), rotationState.ptr())));
	LayerCache<GlobalNamespace::SliderData> burstCache(beatmapSaveData->burstSliders,
		safe_ptr(BeatmapDataLoaderVersion3::BeatmapDataLoader::BurstSliderConverter::New_ctor(bpmState.ptr(), rotationState.ptr())));
	LayerCache<GlobalNamespace::SliderData> sliderCache(beatmapSaveData->sliders,
		safe_ptr(BeatmapDataLoaderVersion3::BeatmapDataLoader::SliderConverter::New_ctor(bpmState.ptr(), rotationState.ptr())));
	LayerCache<GlobalNamespace::WaypointData> waypointCache(beatmapSaveData->waypoints,
		safe_ptr(BeatmapDataLoaderVersion3::BeatmapDataLoader::WaypointConverter::New_ctor(bpmState.ptr(), rotationState.ptr())));
	restoreHook = [&](GlobalNamespace::BeatmapObjectData *const object) {
		if(GlobalNamespace::NoteData *const data = i2c::try_cast<GlobalNamespace::NoteData*>(object)) {
			if(data->gameplayType == GlobalNamespace::NoteData::GameplayType::Bomb)
				bombCache.restore(data);
			else
				noteCache.restore(data);
		} else if(GlobalNamespace::ObstacleData *const obstacleData = i2c::try_cast<GlobalNamespace::ObstacleData*>(object)) {
			obstacleCache.restore(obstacleData);
		} else if(GlobalNamespace::SliderData *const sliderData = i2c::try_cast<GlobalNamespace::SliderData*>(object)) {
			if(sliderData->sliderType == GlobalNamespace::SliderData::Type::Burst)
				burstCache.restore(sliderData);
			else
				sliderCache.restore(sliderData);
		} else if(GlobalNamespace::WaypointData *const waypointData = i2c::try_cast<GlobalNamespace::WaypointData*>(object)) {
			waypointCache.restore(waypointData);
		}
	};
	safe_ptr<GlobalNamespace::BeatmapData*> result = BeatmapDataLoaderVersion3_BeatmapDataLoader_GetBeatmapDataFromSaveData(
		beatmapSaveData, defaultLightshowSaveData, beatmapDifficulty, startBpm, loadingForDesignatedEnvironment,
		environmentKeywords, environmentLightGroups, playerSpecificSettings, lightEventConverter, stopwatch);
	restoreHook = [](GlobalNamespace::BeatmapObjectData*) {};
	if(noteCache.failCount || bombCache.failCount || obstacleCache.failCount || sliderCache.failCount || burstCache.failCount || waypointCache.failCount) {
		logger.error("Failed to restore {} notes, {} bombs, {} obstacles, {} sliders, {} burst sliders, and {} waypoints",
			noteCache.failCount, bombCache.failCount, obstacleCache.failCount, sliderCache.failCount, burstCache.failCount, waypointCache.failCount);
		return nullptr;
	}
	return result.ptr();
}

MAKE_HOOK_MATCH(BeatmapObjectsInTimeRowProcessor_HandleCurrentTimeSliceAllNotesAndSlidersDidFinishTimeSlice,
		&GlobalNamespace::BeatmapObjectsInTimeRowProcessor::HandleCurrentTimeSliceAllNotesAndSlidersDidFinishTimeSlice, void,
		GlobalNamespace::BeatmapObjectsInTimeRowProcessor *const self,
		GlobalNamespace::BeatmapObjectsInTimeRowProcessor::TimeSliceContainer_1<GlobalNamespace::BeatmapDataItem*>* allObjectsTimeSlice, float nextTimeSliceTime) {
	if (!active) {
		BeatmapObjectsInTimeRowProcessor_HandleCurrentTimeSliceAllNotesAndSlidersDidFinishTimeSlice(self, allObjectsTimeSlice, nextTimeSliceTime);
		return;
	}
	std::unordered_map<int32_t, std::vector<GlobalNamespace::NoteData*>> columns = {};
	System::Collections::Generic::IReadOnlyList_1<GlobalNamespace::BeatmapDataItem*> *const items = allObjectsTimeSlice->items;
	for(int32_t i = 0, itemCount = items->i___System__Collections__Generic__IReadOnlyCollection_1_T_()->Count; i < itemCount; ++i) {
		if(GlobalNamespace::NoteData *const note = i2c::try_cast<GlobalNamespace::NoteData*>(items->get_Item(i))) {
			std::vector<GlobalNamespace::NoteData*> *const column = &columns.try_emplace(note->lineIndex).first->second;
			column->insert(std::find_if(column->begin(), column->end(), [lineLayer = note->noteLineLayer](GlobalNamespace::NoteData *const e) {
				return e->noteLineLayer > lineLayer;
			}), note);
			note->lineIndex = std::clamp(note->lineIndex, 0, 3);
		}
	}
	BeatmapObjectsInTimeRowProcessor_HandleCurrentTimeSliceAllNotesAndSlidersDidFinishTimeSlice(self, allObjectsTimeSlice, nextTimeSliceTime);
	for(const auto& [lineIndex, notes] : columns) {
		for(uint32_t i = 0; i < notes.size(); ++i) {
			notes[i]->SetBeforeJumpNoteLineLayer(static_cast<int32_t>(i));
			notes[i]->lineIndex = lineIndex;
		}
	}
}

static bool IsPrecisionLane(int32_t lane) {
	return lane <= -1000 || lane >= 1000;
}

static float PrecisionLaneOffset(int32_t lane) {
	const int32_t laneInThousandths = lane < 0 ? lane + 1000 : lane - 1000;
	return static_cast<float>(laneInThousandths) *
		(GlobalNamespace::StaticBeatmapObjectSpawnMovementData::kNoteLinesDistance / 1000.f);
}

MAKE_HOOK_MATCH(BeatmapObjectSpawnMovementData_GetNoteOffset,
		&GlobalNamespace::BeatmapObjectSpawnMovementData::GetNoteOffset, UnityEngine::Vector3,
		GlobalNamespace::BeatmapObjectSpawnMovementData *const self, int32_t noteLineIndex, GlobalNamespace::NoteLineLayer noteLineLayer) {
	if (!active || !IsPrecisionLane(noteLineIndex))
		return BeatmapObjectSpawnMovementData_GetNoteOffset(self, noteLineIndex, noteLineLayer);
	const auto laneZero = BeatmapObjectSpawnMovementData_GetNoteOffset(self, 0, noteLineLayer);
	return UnityEngine::Vector3::op_Addition(
		laneZero, UnityEngine::Vector3::op_Multiply(self->_rightVec, PrecisionLaneOffset(noteLineIndex)));
}

MAKE_HOOK_MATCH(StaticBeatmapObjectSpawnMovementData_Get2DNoteOffset,
		&GlobalNamespace::StaticBeatmapObjectSpawnMovementData::Get2DNoteOffset, UnityEngine::Vector2,
		int32_t noteLineIndex, int32_t noteLinesCount, GlobalNamespace::NoteLineLayer noteLineLayer) {
	if (!active || !IsPrecisionLane(noteLineIndex))
		return StaticBeatmapObjectSpawnMovementData_Get2DNoteOffset(noteLineIndex, noteLinesCount, noteLineLayer);
	const auto laneZero = StaticBeatmapObjectSpawnMovementData_Get2DNoteOffset(0, noteLinesCount, noteLineLayer);
	return UnityEngine::Vector2(laneZero.x + PrecisionLaneOffset(noteLineIndex), laneZero.y);
}

MAKE_HOOK_MATCH(BeatmapObjectSpawnMovementData_GetObstacleOffset,
		&GlobalNamespace::BeatmapObjectSpawnMovementData::GetObstacleOffset, UnityEngine::Vector3,
		GlobalNamespace::BeatmapObjectSpawnMovementData *const self, int32_t noteLineIndex, GlobalNamespace::NoteLineLayer noteLineLayer) {
	if (!active || !IsPrecisionLane(noteLineIndex))
		return BeatmapObjectSpawnMovementData_GetObstacleOffset(self, noteLineIndex, noteLineLayer);
	const auto laneZero = BeatmapObjectSpawnMovementData_GetObstacleOffset(self, 0, noteLineLayer);
	return UnityEngine::Vector3::op_Addition(
		laneZero, UnityEngine::Vector3::op_Multiply(self->_rightVec, PrecisionLaneOffset(noteLineIndex)));
}

MAKE_HOOK_MATCH(BeatmapObjectSpawnMovementData_HighestJumpPosYForLineLayer, &GlobalNamespace::BeatmapObjectSpawnMovementData::HighestJumpPosYForLineLayer, float, GlobalNamespace::BeatmapObjectSpawnMovementData *const self, GlobalNamespace::NoteLineLayer lineLayer) {
	float result = BeatmapObjectSpawnMovementData_HighestJumpPosYForLineLayer(self, lineLayer);
	if(!active)
		return result;
	const float delta = (self->_topLinesHighestJumpPosY - self->_upperLinesHighestJumpPosY);
	if(lineLayer.value__ >= 1000 || lineLayer.value__ <= -1000)
		return self->_upperLinesHighestJumpPosY - delta - delta + self->_jumpOffsetYProvider->get_jumpOffsetY() +
			static_cast<float>(lineLayer.value__) * (delta / 1000.f);
	if(static_cast<uint32_t>(lineLayer.value__) > 2u)
		return self->_upperLinesHighestJumpPosY - delta + self->_jumpOffsetYProvider->get_jumpOffsetY() + (static_cast<float>(lineLayer.value__) * delta);
	return result;
}

MAKE_HOOK_MATCH(ColorNoteVisuals_HandleNoteControllerDidInit, &GlobalNamespace::ColorNoteVisuals::HandleNoteControllerDidInit,
		void, GlobalNamespace::ColorNoteVisuals *const self, GlobalNamespace::NoteControllerBase *const noteController) {
	if(active) {
		GlobalNamespace::NoteData *const note = self->_noteController->noteData;
		const int32_t cutDirection = note->cutDirection.value__;
		if(cutDirection >= 2000 && cutDirection <= 2360) {
			note->cutDirection = GlobalNamespace::NoteCutDirection::Any;
			ColorNoteVisuals_HandleNoteControllerDidInit(self, noteController);
			note->cutDirection = cutDirection;
			return;
		}
	}
	ColorNoteVisuals_HandleNoteControllerDidInit(self, noteController);
}

MAKE_HOOK_MATCH(NoteBasicCutInfoHelper_GetBasicCutInfo, &GlobalNamespace::NoteBasicCutInfoHelper::GetBasicCutInfo, void, UnityEngine::Transform *const noteTransform,
		const GlobalNamespace::ColorType colorType, GlobalNamespace::NoteCutDirection cutDirection, const GlobalNamespace::SaberType saberType, const float saberBladeSpeed,
		const UnityEngine::Vector3 cutDirVec, const float cutAngleTolerance, const by_ref<bool> directionOK, const by_ref<bool> speedOK, const by_ref<bool> saberTypeOK,
		const by_ref<float> cutDirDeviation, const by_ref<float> cutDirAngle) {
	if(active && cutDirection.value__ >= 2000 && cutDirection.value__ <= 2360)
		cutDirection = GlobalNamespace::NoteCutDirection::Any;
	NoteBasicCutInfoHelper_GetBasicCutInfo(noteTransform, colorType, cutDirection, saberType, saberBladeSpeed, cutDirVec, cutAngleTolerance, directionOK, speedOK, saberTypeOK, cutDirDeviation, cutDirAngle);
}

MAKE_HOOK_MATCH(NoteCutDirectionExtensions_Rotation, &GlobalNamespace::NoteCutDirectionExtensions::Rotation, UnityEngine::Quaternion, GlobalNamespace::NoteCutDirection cutDirection, float offset) {
	UnityEngine::Quaternion result = NoteCutDirectionExtensions_Rotation(cutDirection, offset);
	if(!active)
		return result;
	if(cutDirection.value__ >= 1000 && cutDirection.value__ <= 1360) {
		result = UnityEngine::Quaternion();
		result.set_eulerAngles(UnityEngine::Vector3(0, 0, static_cast<float>(1000 - cutDirection.value__)));
	} else if(cutDirection.value__ >= 2000 && cutDirection.value__ <= 2360) {
		result = UnityEngine::Quaternion();
		result.set_eulerAngles(UnityEngine::Vector3(0, 0, static_cast<float>(2000 - cutDirection.value__)));
	}
	return result;
}

MAKE_HOOK_MATCH(NoteCutDirectionExtensions_Direction,
		&GlobalNamespace::NoteCutDirectionExtensions::Direction, UnityEngine::Vector2, const GlobalNamespace::NoteCutDirection cutDirection) {
	UnityEngine::Vector2 result = {};
	if constexpr(UseOrigHooks) {
		switch(cutDirection) {
			case GlobalNamespace::NoteCutDirection::Left: result = UnityEngine::Vector2(-1, 0); break;
			case GlobalNamespace::NoteCutDirection::Right: result = UnityEngine::Vector2(1, 0); break;
			case GlobalNamespace::NoteCutDirection::Up: result = UnityEngine::Vector2(0, 1); break;
			case GlobalNamespace::NoteCutDirection::Down: result = UnityEngine::Vector2(0, -1); break;
			case GlobalNamespace::NoteCutDirection::UpLeft: result = UnityEngine::Vector2(-.7071f, .7071f); break;
			case GlobalNamespace::NoteCutDirection::UpRight: result = UnityEngine::Vector2(.7071f, .7071f); break;
			case GlobalNamespace::NoteCutDirection::DownLeft: result = UnityEngine::Vector2(-.7071f, -.7071f); break;
			case GlobalNamespace::NoteCutDirection::DownRight: result = UnityEngine::Vector2(.7071f, -.7071f); break;
			default:;
		}
	} else {
		result = NoteCutDirectionExtensions_Direction(cutDirection);
	}
	if(!active)
		return result;
	int32_t offset = 2000;
	if(cutDirection.value__ >= 1000 && cutDirection.value__ <= 1360)
		offset = 1000;
	else if(cutDirection.value__ < 2000 || cutDirection.value__ > 2360)
		return result;
	const auto quaternion = UnityEngine::Quaternion::Euler(0, 0, static_cast<float>(offset - cutDirection.value__));
	const auto dir = UnityEngine::Quaternion::op_Multiply(quaternion, UnityEngine::Vector3::get_down());
	return UnityEngine::Vector2(dir.x, dir.y);
}

MAKE_HOOK_MATCH(NoteCutDirectionExtensions_RotationAngle,
		&GlobalNamespace::NoteCutDirectionExtensions::RotationAngle, float, const GlobalNamespace::NoteCutDirection cutDirection) {
	float result = 0;
	if constexpr(UseOrigHooks) {
		switch(cutDirection) {
			case GlobalNamespace::NoteCutDirection::Left: result = -90; break;
			case GlobalNamespace::NoteCutDirection::Right: result = 90; break;
			case GlobalNamespace::NoteCutDirection::Up: result = -180; break;
			case GlobalNamespace::NoteCutDirection::Down: result = 0; break;
			case GlobalNamespace::NoteCutDirection::UpLeft: result = -135; break;
			case GlobalNamespace::NoteCutDirection::UpRight: result = 135; break;
			case GlobalNamespace::NoteCutDirection::DownLeft: result = -45; break;
			case GlobalNamespace::NoteCutDirection::DownRight: result = 45; break;
			default:;
		}
	} else {
		result = NoteCutDirectionExtensions_RotationAngle(cutDirection);
	}
	if(!active)
		return result;
	if(cutDirection.value__ >= 1000 && cutDirection.value__ <= 1360)
		return static_cast<float>(1000 - cutDirection.value__);
	if(cutDirection.value__ >= 2000 && cutDirection.value__ <= 2360)
		return static_cast<float>(2000 - cutDirection.value__);
	return result;
}

MAKE_HOOK_MATCH(NoteCutDirectionExtensions_Mirrored, &GlobalNamespace::NoteCutDirectionExtensions::Mirrored, GlobalNamespace::NoteCutDirection, GlobalNamespace::NoteCutDirection cutDirection) {
	GlobalNamespace::NoteCutDirection result = NoteCutDirectionExtensions_Mirrored(cutDirection);
	if(!active)
		return result;
	if(cutDirection.value__ >= 1000 && cutDirection.value__ <= 1360)
		return 2360 - cutDirection.value__;
	if(cutDirection.value__ >= 2000 && cutDirection.value__ <= 2360)
		return 4360 - cutDirection.value__;
	return result;
}

static std::optional<int32_t> MirrorPrecisionLineIndex(const int32_t lineIndex) {
	if(lineIndex >= 1000 || lineIndex <= -1000)
		return ((lineIndex > -1000 && lineIndex < 4000) ? 5000 : 3000) - lineIndex;
	if(static_cast<uint32_t>(lineIndex) > 3u)
		return 3 - lineIndex;
	return std::nullopt;
}

MAKE_HOOK_MATCH(NoteData_Mirror, &GlobalNamespace::NoteData::Mirror, void, GlobalNamespace::NoteData *const self, int32_t lineCount) {
	const int32_t lineIndex = self->lineIndex, flipLineIndex = self->flipLineIndex;
	NoteData_Mirror(self, lineCount);
	if(!active)
		return;
	if(const std::optional<int32_t> newLineIndex = MirrorPrecisionLineIndex(lineIndex))
		self->set_lineIndex(*newLineIndex);
	if(const std::optional<int32_t> newFlipLineIndex = MirrorPrecisionLineIndex(flipLineIndex))
		self->set_flipLineIndex(*newFlipLineIndex);
}

static float DecodePrecisionCoordinate(int32_t value) {
	if (!IsPrecisionLane(value))
		return static_cast<float>(value);
	return static_cast<float>(value < 0 ? value + 1000 : value - 1000) / 1000.f;
}

MAKE_HOOK_MATCH(BeatmapObjectSpawnMovementData_GetJumpingNoteSpawnData,
		&GlobalNamespace::BeatmapObjectSpawnMovementData::GetJumpingNoteSpawnData, GlobalNamespace::NoteSpawnData,
		GlobalNamespace::BeatmapObjectSpawnMovementData* self, GlobalNamespace::NoteData* note) {
	const int32_t lane = note->lineIndex, flip = note->flipLineIndex;
	const auto layer = note->noteLineLayer, beforeJumpLayer = note->beforeJumpNoteLineLayer;
	if (!active || !(IsPrecisionLane(lane) || IsPrecisionLane(flip) || IsPrecisionLane(layer.value__) || IsPrecisionLane(beforeJumpLayer.value__)))
		return BeatmapObjectSpawnMovementData_GetJumpingNoteSpawnData(self, note);

	const float decodedLane = DecodePrecisionCoordinate(lane);
	const float decodedLayer = DecodePrecisionCoordinate(layer.value__);
	// The row processor receives clamped stock lanes. Its flip and stack
	// data cannot distinguish distinct coordinates in a precision formation.
	const bool customPosition = decodedLane < 0.f || decodedLane > 3.f ||
		decodedLayer < 0.f || decodedLayer > 2.f ||
		decodedLane != std::trunc(decodedLane) || decodedLayer != std::trunc(decodedLayer);
	const float decodedFlip = customPosition ? decodedLane : DecodePrecisionCoordinate(flip);
	const float decodedBeforeJump = customPosition ? decodedLayer : DecodePrecisionCoordinate(beforeJumpLayer.value__);
	const float flipSide = note->get_flipYSide();
	const int32_t baseLane = static_cast<int32_t>(decodedLane);
	const int32_t baseFlip = static_cast<int32_t>(decodedFlip);
	const int32_t baseLayer = IsPrecisionLane(layer.value__) ? std::clamp(static_cast<int32_t>(decodedLayer), 0, 2) : layer.value__;
	const int32_t baseBeforeJump = (customPosition || IsPrecisionLane(beforeJumpLayer.value__)) ?
		std::clamp(static_cast<int32_t>(decodedBeforeJump), 0, 2) : beforeJumpLayer.value__;

	note->set_lineIndex(baseLane);
	note->set_flipLineIndex(baseFlip);
	if (customPosition)
		note->set_flipYSide(0.f);
	note->noteLineLayer = baseLayer;
	note->SetBeforeJumpNoteLineLayer(baseBeforeJump);
	auto result = BeatmapObjectSpawnMovementData_GetJumpingNoteSpawnData(self, note);
	note->set_lineIndex(lane);
	note->set_flipLineIndex(flip);
	if (customPosition)
		note->set_flipYSide(flipSide);
	note->noteLineLayer = layer;
	note->SetBeforeJumpNoteLineLayer(beforeJumpLayer.value__);

	constexpr float laneDistance = GlobalNamespace::StaticBeatmapObjectSpawnMovementData::kNoteLinesDistance;
	const auto laneOffset = UnityEngine::Vector3::op_Multiply(self->_rightVec, (decodedLane - baseLane) * laneDistance);
	const auto flipOffset = UnityEngine::Vector3::op_Multiply(self->_rightVec, (decodedFlip - baseFlip) * laneDistance);
	result.moveStartOffset = UnityEngine::Vector3::op_Addition(result.moveStartOffset, flipOffset);
	result.moveEndOffset = UnityEngine::Vector3::op_Addition(result.moveEndOffset, flipOffset);
	result.jumpEndOffset = UnityEngine::Vector3::op_Addition(result.jumpEndOffset, laneOffset);
	const float layerDistance = GlobalNamespace::StaticBeatmapObjectSpawnMovementData::LineYPosForLineLayer(GlobalNamespace::NoteLineLayer::Top) -
		GlobalNamespace::StaticBeatmapObjectSpawnMovementData::LineYPosForLineLayer(GlobalNamespace::NoteLineLayer::Upper);
	result.moveStartOffset.y += (decodedBeforeJump - baseBeforeJump) * layerDistance;
	result.moveEndOffset.y += (decodedBeforeJump - baseBeforeJump) * layerDistance;
	result.jumpEndOffset.y += (decodedLayer - baseLayer) * layerDistance;
	return result;
}

MAKE_HOOK_MATCH(BeatmapObjectSpawnMovementData_GetObstacleSpawnData,
		&GlobalNamespace::BeatmapObjectSpawnMovementData::GetObstacleSpawnData, GlobalNamespace::ObstacleSpawnData,
		GlobalNamespace::BeatmapObjectSpawnMovementData* self, GlobalNamespace::ObstacleData* wall) {
	const int32_t lane = wall->lineIndex, width = wall->width, height = wall->height;
	const auto layer = wall->lineLayer;
	if (!active || !(IsPrecisionLane(lane) || IsPrecisionLane(width) || IsPrecisionLane(height) ||
			IsPrecisionLane(layer.value__) || height > 2))
		return BeatmapObjectSpawnMovementData_GetObstacleSpawnData(self, wall);

	const float decodedLane = DecodePrecisionCoordinate(lane);
	const int32_t baseLane = static_cast<int32_t>(decodedLane);
	const bool encodedWidth = IsPrecisionLane(width);
	const int32_t baseWidth = encodedWidth ? 1 : width;
	const bool encodedLayer = IsPrecisionLane(layer.value__);
	const int32_t baseLayer = encodedLayer ? 0 : layer.value__;
	wall->lineIndex = baseLane;
	wall->width = baseWidth;
	wall->lineLayer = baseLayer;
	if (IsPrecisionLane(height) || height > 2)
		wall->height = 1;
	auto result = BeatmapObjectSpawnMovementData_GetObstacleSpawnData(self, wall);
	wall->lineIndex = lane;
	wall->width = width;
	wall->lineLayer = layer;
	wall->height = height;

	constexpr float laneDistance = GlobalNamespace::StaticBeatmapObjectSpawnMovementData::kNoteLinesDistance;
	float shift = (decodedLane - baseLane) * laneDistance;
	if (encodedWidth) {
		const float decodedWidth = DecodePrecisionCoordinate(width) * laneDistance;
		shift += (decodedWidth - result.obstacleWidth) * .5f;
		result.obstacleWidth = decodedWidth;
	}
	result.moveOffset = UnityEngine::Vector3::op_Addition(
		result.moveOffset, UnityEngine::Vector3::op_Multiply(self->_rightVec, shift));
	const float baseY = GlobalNamespace::StaticBeatmapObjectSpawnMovementData::LineYPosForLineLayer(GlobalNamespace::NoteLineLayer::Base);
	const float upperY = GlobalNamespace::StaticBeatmapObjectSpawnMovementData::LineYPosForLineLayer(GlobalNamespace::NoteLineLayer::Upper);
	const float layerDistance = GlobalNamespace::StaticBeatmapObjectSpawnMovementData::LineYPosForLineLayer(GlobalNamespace::NoteLineLayer::Top) - upperY;
	if (encodedLayer)
		result.moveOffset.y += upperY - layerDistance - baseY + DecodePrecisionCoordinate(layer.value__) * layerDistance;
	if (IsPrecisionLane(height) || height > 2)
		result.obstacleHeight = DecodePrecisionCoordinate(height) * layerDistance;
	return result;
}

static int32_t ToNormalizedPrecisionIndex(int32_t index) {
	if(index <= -1000)
		return index + 1000;
	if(index >= 1000)
		return index - 1000;
	return index * 1000;
}

MAKE_HOOK_MATCH(ObstacleData_Mirror, &GlobalNamespace::ObstacleData::Mirror, void, GlobalNamespace::ObstacleData *const self, int32_t lineCount) {
	int32_t lineIndex = self->lineIndex;
	ObstacleData_Mirror(self, lineCount);
	if(!active)
		return;
	if(lineIndex >= 1000 || lineIndex <= -1000 || self->width >= 1000 || self->width <= -1000) {
		const int32_t newIndex = 4000 - ToNormalizedPrecisionIndex(lineIndex) - ToNormalizedPrecisionIndex(self->width);
		self->lineIndex = (newIndex < 0) ? newIndex - 1000 : newIndex + 1000;
	} else if(static_cast<uint32_t>(lineIndex) > 3u) {
		self->lineIndex = 4 - lineIndex - self->width;
	}
}

MAKE_HOOK_MATCH(SliderData_Mirror, &GlobalNamespace::SliderData::Mirror, void, GlobalNamespace::SliderData *const self, int32_t lineCount) {
	const int32_t headLineIndex = self->headLineIndex, tailLineIndex = self->tailLineIndex;
	SliderData_Mirror(self, lineCount);
	if(!active)
		return;
	if(const std::optional<int32_t> newHeadLineIndex = MirrorPrecisionLineIndex(headLineIndex))
		self->headLineIndex = *newHeadLineIndex;
	if(const std::optional<int32_t> newTailLineIndex = MirrorPrecisionLineIndex(tailLineIndex))
		self->tailLineIndex = *newTailLineIndex;
}

MAKE_HOOK_MATCH(SliderMeshController_CutDirectionToControlPointPosition,
		&GlobalNamespace::SliderMeshController::CutDirectionToControlPointPosition, UnityEngine::Vector3,
		GlobalNamespace::NoteCutDirection noteCutDirection, float angleOffset) {
	const int32_t angle = noteCutDirection.value__;
	if (active && ((angle >= 1000 && angle <= 1360) || (angle >= 2000 && angle <= 2360))) {
		const int32_t base = angle >= 2000 ? 2000 : 1000;
		const auto quaternion = UnityEngine::Quaternion::Euler(0, 0, angleOffset + static_cast<float>(base - angle));
		return UnityEngine::Quaternion::op_Multiply(quaternion, UnityEngine::Vector3::get_down());
	}
	return SliderMeshController_CutDirectionToControlPointPosition(noteCutDirection, angleOffset);
}

MAKE_HOOK_MATCH(StaticBeatmapObjectSpawnMovementData_LineYPosForLineLayer,
		&GlobalNamespace::StaticBeatmapObjectSpawnMovementData::LineYPosForLineLayer, float, GlobalNamespace::NoteLineLayer lineLayer) {
	const int32_t layer = lineLayer.value__;
	if (!active || (layer >= 0 && layer <= 2))
		return StaticBeatmapObjectSpawnMovementData_LineYPosForLineLayer(lineLayer);
	const float upper = StaticBeatmapObjectSpawnMovementData_LineYPosForLineLayer(GlobalNamespace::NoteLineLayer::Upper);
	const float top = StaticBeatmapObjectSpawnMovementData_LineYPosForLineLayer(GlobalNamespace::NoteLineLayer::Top);
	const float delta = top - upper;
	if (layer >= 1000 || layer <= -1000)
		return upper - delta * 2 + static_cast<float>(layer) * (delta / 1000.f);
	return upper - delta + static_cast<float>(layer) * delta;
}

extern "C" void setup(CModInfo*);
extern "C" [[gnu::visibility("default")]] void setup(CModInfo *const modInfo) {
	*modInfo = {
		.id = "MappingExtensions",
		.version = "0.25.5",
		.version_long = 20,
	};
}

extern "C" void late_load();
extern "C" [[gnu::visibility("default")]] void late_load() {
	i2c::functions::initialize();

	INSTALL_HOOK(logger, GameplayCoreSceneSetupData_LoadTransformedBeatmapDataAsync);
	if(const std::vector<modloader::ModData> loaded = modloader::get_loaded(); std::find_if(loaded.begin(), loaded.end(), [](const modloader::ModData &data) {
				return data.info.id == "CustomJSONData";
			}) == loaded.end()) {
		INSTALL_HOOK(logger, BeatmapData_AddBeatmapObjectData);
		INSTALL_HOOK(logger, V2ConvertNote);
		INSTALL_HOOK(logger, V2ConvertObstacle);
		INSTALL_HOOK(logger, V2ConvertSlider);
		INSTALL_HOOK(logger, V2ConvertWaypoint);
		INSTALL_HOOK(logger, BeatmapDataLoaderVersion2_6_0AndEarlier_BeatmapDataLoader_GetBeatmapDataFromSaveData);
		INSTALL_HOOK(logger, BeatmapDataLoaderVersion3_BeatmapDataLoader_GetBeatmapDataFromSaveData);
	} else {
		logger.info("CustomJSONData is loaded; relying on it for v2/v3 preservation");
	}

	INSTALL_HOOK(logger, BeatmapObjectsInTimeRowProcessor_HandleCurrentTimeSliceAllNotesAndSlidersDidFinishTimeSlice);
	INSTALL_HOOK(logger, BeatmapObjectSpawnMovementData_GetNoteOffset);
	INSTALL_HOOK(logger, StaticBeatmapObjectSpawnMovementData_Get2DNoteOffset);
	INSTALL_HOOK(logger, BeatmapObjectSpawnMovementData_GetObstacleOffset);
	INSTALL_HOOK(logger, BeatmapObjectSpawnMovementData_HighestJumpPosYForLineLayer);
	INSTALL_HOOK(logger, ColorNoteVisuals_HandleNoteControllerDidInit);
	INSTALL_HOOK(logger, NoteBasicCutInfoHelper_GetBasicCutInfo);
	INSTALL_HOOK(logger, NoteCutDirectionExtensions_Rotation);
	INSTALL_HOOK(logger, NoteCutDirectionExtensions_Mirrored);
	INSTALL_HOOK(logger, NoteData_Mirror);
	INSTALL_HOOK(logger, BeatmapObjectSpawnMovementData_GetJumpingNoteSpawnData);
	INSTALL_HOOK(logger, BeatmapObjectSpawnMovementData_GetObstacleSpawnData);
	INSTALL_HOOK(logger, ObstacleData_Mirror);
	INSTALL_HOOK(logger, SliderData_Mirror);
	INSTALL_HOOK(logger, SliderMeshController_CutDirectionToControlPointPosition);
	INSTALL_HOOK(logger, StaticBeatmapObjectSpawnMovementData_LineYPosForLineLayer);
	if constexpr(UseOrigHooks) {
		INSTALL_HOOK_ORIG(logger, NoteCutDirectionExtensions_Direction);
		INSTALL_HOOK_ORIG(logger, NoteCutDirectionExtensions_RotationAngle);
	} else {
		INSTALL_HOOK(logger, NoteCutDirectionExtensions_Direction);
		INSTALL_HOOK(logger, NoteCutDirectionExtensions_RotationAngle);
	}

	for(const std::string_view name : requirementNames)
		SongCore::API::Capabilities::RegisterCapability(name);
}

#include <GlobalNamespace/zzzz__BeatmapData_impl.hpp>
#include <GlobalNamespace/zzzz__BpmTimeProcessor_impl.hpp>
#include <GlobalNamespace/zzzz__IJumpOffsetYProvider_impl.hpp>
#include <GlobalNamespace/zzzz__NoteControllerBase_impl.hpp>
#include <GlobalNamespace/zzzz__RotationTimeProcessor_impl.hpp>
#include <System/Collections/Generic/zzzz__IReadOnlyCollection_1_impl.hpp>
#include <System/Collections/Generic/zzzz__IReadOnlyList_1_impl.hpp>
#include <System/Collections/Generic/zzzz__LinkedListNode_1_impl.hpp>
