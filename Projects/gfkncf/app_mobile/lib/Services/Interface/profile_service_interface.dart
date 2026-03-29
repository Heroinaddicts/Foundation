import 'package:app_mobile/Core/Api/app_models.dart';

abstract class ProfileServiceInterface {
  Future<ProfileSnapshot> loadProfile();
}
