-- ===========================================================
-- Title		:	usp_RegisterSale
-- Author		:	ÀÌÃ¢¿ë / Chang-yong Lee (sibukano@ncsoft.com)
-- Create date	:	2011-07-04
-- Description	:	ÆÇ¸Å µî·Ï
-- ===========================================================
CREATE PROCEDURE dbo.usp_RegisterSale
(
	@SaleID					BIGINT,
	@SellerPCID				BIGINT,
	@PawnID					BIGINT,
	@UnitPrice				BIGINT,
	@SaleDuration			INT,
	@SaleExpirationTime		DATETIME	OUTPUT,
	-- Item
	@ItemCommonCategory		TINYINT,
	@ItemFirstCategory		TINYINT,
	@ItemSecondCategory		TINYINT,
	@ItemThirdCategory		TINYINT,
	@ItemType				TINYINT,
	@ItemInstanceID			BIGINT,
	@ItemDataID				INT,
	@ItemLevel				SMALLINT,
	@ItemExp				INT,
	@ItemAmount				INT,
	@ItemGrade				TINYINT,
	@ItemEquipLevel			TINYINT,
	@ItemXmlData			NVARCHAR(1024)
)
AS
BEGIN
	SET NOCOUNT, XACT_ABORT ON;
	
	SET @SaleExpirationTime = NULL;
	
	DECLARE	@INIT_TRANCOUNT		INT	= @@TRANCOUNT,
			-- Error Code
			@ERR_SUCCESS		INT = 0,
			@ERR_FAILURE		INT = 1;
	
	BEGIN TRY
		-- Transaction validity check
		IF	(@@NESTLEVEL = 1 AND @INIT_TRANCOUNT > 0)
			RAISERROR(N'invalid initial transaction, init trancount:%d', 16, @ERR_FAILURE, @INIT_TRANCOUNT);
		
		-- Parameter validity check
		IF	(	ISNULL(@SaleID, -1) <= 0
				OR	ISNULL(@SellerPCID, -1) <= 0
				OR	ISNULL(@PawnID, -1) <= 0
				OR	ISNULL(@UnitPrice, -1) <= 0
				OR	ISNULL(@SaleDuration, -1) <= 0	)
			RAISERROR(N'invalid parameter, saleId:0x%I64X, sellerPcId:0x%I64X, pawnId:0x%I64X, unitPrice:%I64d, saleDuration:%d', 16, @ERR_FAILURE, @SaleID, @SellerPCID, @PawnID, @UnitPrice, @SaleDuration);
		
		IF	(	ISNULL(@ItemCommonCategory, 0) = 0
				OR	ISNULL(@ItemFirstCategory, 0) = 0
				OR	ISNULL(@ItemSecondCategory, 0) = 0
				OR	ISNULL(@ItemThirdCategory, 0) = 0
				OR	ISNULL(@ItemType, 0) = 0
				OR	ISNULL(@ItemInstanceID, -1) <= 0
				OR	ISNULL(@ItemDataID, -1) <= 0
				OR	ISNULL(@ItemLevel, -1) <= 0
				OR	ISNULL(@ItemExp, -1) < 0
				OR	ISNULL(@ItemAmount, -1) <= 0
				OR	ISNULL(@ItemGrade, 0) = 0
				OR	ISNULL(@ItemEquipLevel, 0) = 0
				OR	(@ItemXmlData IS NOT NULL AND LEN(@ItemXmlData) <= 0)	)
			RAISERROR(N'invalid item parameter, saleId:0x%I64X, sellerPcId:0x%I64X, commonCategory:%d, firstCategory:%d, secondCategory:%d, thirdCategory:%d, itemType:%d, instanceId:0x%I64X, dataId:%d, level:%d, exp:%d, amount:%d, grade:%d, equipLevel:%d', 16, @ERR_FAILURE,
												@SaleID, @SellerPCID, @ItemCommonCategory, @ItemFirstCategory, @ItemSecondCategory, @ItemThirdCategory, @ItemType, @ItemInstanceID, @ItemDataID, @ItemLevel, @ItemExp, @ItemAmount, @ItemGrade, @ItemEquipLevel);
		
		IF	(@INIT_TRANCOUNT = 0)
			BEGIN TRAN
		
		BEGIN
			DECLARE	@saleType		TINYINT		= 0,
					@salePrice		BIGINT		= 0,
					@bidUnitPrice	BIGINT		= 0,
					@currentTime	DATETIME	= GETDATE();
			
			SET		@SaleExpirationTime	= DATEADD(SECOND, @SaleDuration, @currentTime);
			
			UPDATE	dbo.Sale
			SET		PawnID					= @PawnID,
					UnitPrice				= @UnitPrice,
					SaleStatus				= 2,	-- ÆÇ¸Å Áß
					LastStatusUpdateTime	= @currentTime,
					SaleExpirationTime		= @SaleExpirationTime,
					@saleType				= SaleType,
					@salePrice				= SalePrice,
					@bidUnitPrice			= BidUnitPrice
			WHERE	SaleID		= @SaleID
			AND		SellerPCID	= @SellerPCID
			AND		SaleStatus	= 1;	-- ¿¹¾à Áß
			IF	(@@ROWCOUNT != 1)
				RAISERROR(N'there is no such sale, saleId:0x%I64X, sellerPcId:0x%I64X', 16, @ERR_FAILURE, @SaleID, @SellerPCID);
			
			INSERT INTO dbo.SaleItem (
				SaleID,
				CommonCategory,
				FirstCategory,
				SecondCategory,
				ThirdCategory,
				ItemType,
				InstanceID,
				DataID,
				[Level],
				[Exp],
				Amount,
				Grade,
				EquipLevel,
				ItemXmlData
			)
			VALUES (
				@SaleID,
				@ItemCommonCategory,
				@ItemFirstCategory,
				@ItemSecondCategory,
				@ItemThirdCategory,
				@ItemType,
				@ItemInstanceID,
				@ItemDataID,
				@ItemLevel,
				@ItemExp,
				@ItemAmount,
				@ItemGrade,
				@ItemEquipLevel,
				@ItemXmlData
			);
			
			INSERT INTO dbo.IndexForSearch(
				SaleID,
				SaleType,
				FirstCategory,
				SecondCategory,
				ThirdCategory,
				DataID,
				[Level],
				[Exp],
				Grade,
				EquipLevel,
				SalePrice,
				UnitPrice,
				SaleExpirationTime
			)
			VALUES (
				@SaleID,
				@saleType,
				@ItemFirstCategory,
				@ItemSecondCategory,
				@ItemThirdCategory,
				@ItemDataID,
				@ItemLevel,
				@ItemExp,
				@ItemGrade,
				@ItemEquipLevel,
				@salePrice,
				@UnitPrice,
				@SaleExpirationTime
			);
			
			INSERT INTO dbo.SalePriceHistory(
				SaleID,
				UpdateTime,
				SalePrice,
				UnitPrice,
				BidUnitPrice
			)
			VALUES(
				@SaleID,
				@currentTime,
				@salePrice,
				@UnitPrice,
				@bidUnitPrice
			);
		END
		
		IF	(@INIT_TRANCOUNT = 0)
			COMMIT;
		
		RETURN	@ERR_SUCCESS;
	END TRY
	BEGIN CATCH
		IF	(XACT_STATE() != 0 AND @INIT_TRANCOUNT = 0)	BEGIN
			ROLLBACK;
			EXEC dbo.usp_LogError;
		END
		
		DECLARE	@ERR_NUMBER		INT				= ERROR_NUMBER(),
				@ERR_SEVERITY	INT				= ERROR_SEVERITY(),
				@ERR_STATE		INT				= ERROR_STATE(),
				@ERR_PROCEDURE	NVARCHAR(126)	= ERROR_PROCEDURE(),
				@ERR_MESSAGE	NVARCHAR(2048)	= ERROR_MESSAGE(),
				@ERR_CODE		INT				= @ERR_FAILURE;
		
		IF	(@ERR_NUMBER >= 50000)	BEGIN
			IF	(@ERR_PROCEDURE = OBJECT_NAME(@@PROCID))
				SET	@ERR_CODE = @ERR_STATE;
		END
		
		IF	(@@NESTLEVEL = 1)
			RAISERROR(N'[%s], %s', @ERR_SEVERITY, @ERR_CODE, @ERR_PROCEDURE, @ERR_MESSAGE);
		ELSE
			RAISERROR(@ERR_MESSAGE, @ERR_SEVERITY, @ERR_CODE);
		
		RETURN	@ERR_CODE;
	END CATCH
END
