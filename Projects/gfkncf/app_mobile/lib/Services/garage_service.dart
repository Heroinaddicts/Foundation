import 'package:app_mobile/Core/Api/app_models.dart';
import 'package:app_mobile/Core/Api/ridespec_api_interface.dart';
import 'package:app_mobile/Services/Interface/garage_service_interface.dart';

class GarageService implements GarageServiceInterface {
  GarageService({required RideSpecApiInterface api}) : _api = api;

  final RideSpecApiInterface _api;
  final List<GarageBuild> _localBuilds = <GarageBuild>[];
  int _saveSequence = 3;

  @override
  int get localBuildCount => _localBuilds.length;

  @override
  Future<List<GarageBuild>> loadGarageBuilds() async {
    final remoteBuilds = await _api.fetchGarageBuilds();
    return <GarageBuild>[..._localBuilds, ...remoteBuilds];
  }

  @override
  GarageBuild saveBuild({
    required ConfiguratorBootstrap bootstrap,
    required BuildDraft draft,
  }) {
    final build = draft.toGarageBuild(
      bootstrap: bootstrap,
      sequence: _saveSequence,
    );
    _saveSequence += 1;
    _localBuilds.insert(0, build);
    return build;
  }
}
